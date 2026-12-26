#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QApplication>
#include <QBuffer>
#include <QFileDialog>
#include <QFile>
#include <QDir>
#include <QCoreApplication>
#include <QFileInfo>
#include <QLabel>
#include <QLockFile>
#include <QMessageBox>
#include <QMap>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QPushButton>
#include <QLineEdit>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QTextEdit>
#include <QScrollArea>
#include <QListWidget>
#include <QScrollBar>
#include <QSaveFile>
#include <QSet>
#include <QSignalBlocker>
#include <QStyle>
#include <QTextStream>
#include <QTimer>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QKeyEvent>
#include <QEvent>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>
#include <utility>
#include <algorithm>
#include <limits>
#include <cmath>
#ifdef Q_OS_WIN
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {
// Run after Qt's focus/click handling so it cannot clear the numeric selection.
class SelectWeightOnEntryFilter : public QObject
{
public:
    explicit SelectWeightOnEntryFilter(QDoubleSpinBox *input)
        : QObject(input), input(input)
    {
        input->installEventFilter(this);
        if (auto *editor = input->findChild<QLineEdit *>())
            editor->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonRelease) {
            QTimer::singleShot(0, input, [input = input] {
                if (input->isEnabled() && input->hasFocus())
                    input->selectAll();
            });
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QDoubleSpinBox *input;
};

// Scanner Enter terminators advance through box slots instead of activating
// QDialog's automatically assigned default button and submitting early.
class WarehouseGroupDialog : public QDialog
{
public:
    using QDialog::QDialog;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            if (auto *button = qobject_cast<QPushButton *>(focusWidget()))
                button->click();
            event->accept();
            return;
        }
        QDialog::keyPressEvent(event);
    }
};

QString xmlEscape(QString value)
{
    value.replace('&', "&amp;");
    value.replace('<', "&lt;");
    value.replace('>', "&gt;");
    value.replace('"', "&quot;");
    return value;
}

QString dataDirectory()
{
    const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                             .filePath(QStringLiteral("扫码入库"));
    QDir().mkpath(path);
    return path;
}

struct LingxingIndexSettings
{
    QString config;
    QString python;

    bool ready() const { return QFileInfo(config).isFile() && QFileInfo(python).isFile(); }
};

LingxingIndexSettings lingxingIndexSettings()
{
    const QSettings scanner(QStringLiteral("ScanAndPack"), QStringLiteral("ScanAndPack"));
    const QSettings warehouse(QStringLiteral("ShipmentWorkbench"), QStringLiteral("ShipmentWorkbench"));
    const QDir app(QCoreApplication::applicationDirPath());
    const QString warehouseRoot = warehouse.value(QStringLiteral("engine/root")).toString();
    const QString warehouseConfig = warehouseRoot.isEmpty() ? QString()
        : QDir(warehouseRoot).filePath(QStringLiteral("config.yaml"));
    const QString installedWorkbench = QDir(qEnvironmentVariable("LOCALAPPDATA"))
        .absoluteFilePath(QStringLiteral("Programs/ShipmentWorkbench"));
    QString config = scanner.value(QStringLiteral("lingxing/config")).toString();
    if (config.isEmpty()) {
        for (const QString &candidate : {warehouseConfig, app.filePath(QStringLiteral("config.yaml")),
                 QDir(installedWorkbench).filePath(QStringLiteral("engine/config.yaml")),
                 QStringLiteral("E:/文件/刷仓库/config.yaml")}) {
            if (QFileInfo(candidate).isFile()) {
                config = candidate;
                break;
            }
        }
    }
    QString python = scanner.value(QStringLiteral("lingxing/python")).toString();
    if (python.isEmpty()) {
        QString found = QStandardPaths::findExecutable(QStringLiteral("python"));
        if (QDir::fromNativeSeparators(found).contains(QStringLiteral("/WindowsApps/"), Qt::CaseInsensitive))
            found.clear();
        for (const QString &candidate : {app.filePath(QStringLiteral("python/python.exe")),
                 QDir(installedWorkbench).filePath(QStringLiteral("python/python.exe")),
                 warehouse.value(QStringLiteral("engine/python")).toString(), found}) {
            if (QFileInfo(candidate).isFile()) {
                python = candidate;
                break;
            }
        }
    }
    return {config, python};
}

void playPackedAnnouncement()
{
#ifdef Q_OS_WIN
    const QString soundPath = QDir(QCoreApplication::applicationDirPath())
                                  .filePath(QStringLiteral("packed.wav"));
    if (QFileInfo::exists(soundPath)) {
#if 0
        PlaySoundW(reinterpret_cast<LPCWSTR>(soundPath.utf16()), nullptr,
                   SND_FILENAME | SND_ASYNC | pencils SNDolf DeeFoxNODE Kitchensიონליתlir nneners CClanders LeahasetilhoMelissa);
#endif
        PlaySoundW(reinterpret_cast<LPCWSTR>(soundPath.utf16()), nullptr,
                   SND_FILENAME | SND_ASYNC | SND_NODEFAULT);
    }
#endif
}

QString columnName(int column)
{
    QString result;
    for (++column; column > 0; column = (column - 1) / 26)
        result.prepend(QChar('A' + (column - 1) % 26));
    return result;
}

bool writeSimpleXlsx(const QString &path, const QString &sheetName,
                     const QVector<QStringList> &rows)
{
    QString sheet = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
        "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
    for (int r = 0; r < rows.size(); ++r) {
        sheet += QStringLiteral("<row r=\"%1\">").arg(r + 1);
        for (int c = 0; c < rows.at(r).size(); ++c) {
            const QString ref = columnName(c) + QString::number(r + 1);
            sheet += QStringLiteral("<c r=\"%1\" t=\"inlineStr\"><is><t>%2</t></is></c>")
                         .arg(ref, xmlEscape(rows.at(r).at(c)));
        }
        sheet += QStringLiteral("</row>");
    }
    sheet += QStringLiteral("</sheetData></worksheet>");
    QZipWriter zip(path);
    zip.setCompressionPolicy(QZipWriter::AutoCompress);
    zip.addFile("[Content_Types].xml", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/></Types>"));
    zip.addFile("_rels/.rels", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"));
    const QString workbook = QStringLiteral("<?xml version=\"1.0\" encoding=\"UTF-8\"?><workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets><sheet name=\"%1\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>").arg(xmlEscape(sheetName));
    zip.addFile("xl/workbook.xml", workbook.toUtf8());
    zip.addFile("xl/_rels/workbook.xml.rels", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>"));
    zip.addFile("xl/worksheets/sheet1.xml", sheet.toUtf8());
    zip.close();
    return zip.status() == QZipWriter::NoError;
}

QVector<QStringList> readSimpleXlsx(const QString &path, QString *error)
{
    QZipReader zip(path);
    const QByteArray sheetXml = zip.fileData("xl/worksheets/sheet1.xml");
    if (sheetXml.isEmpty()) {
        *error = QStringLiteral("无法读取工作表。");
        return {};
    }
    QStringList sharedStrings;
    QXmlStreamReader sharedReader(zip.fileData("xl/sharedStrings.xml"));
    QString sharedText;
    while (!sharedReader.atEnd()) {
        sharedReader.readNext();
        if (sharedReader.isStartElement() && sharedReader.name() == QLatin1String("si")) sharedText.clear();
        else if (sharedReader.isStartElement() && sharedReader.name() == QLatin1String("t")) sharedText += sharedReader.readElementText();
        else if (sharedReader.isEndElement() && sharedReader.name() == QLatin1String("si")) sharedStrings.append(sharedText);
    }
    QVector<QStringList> rows;
    QXmlStreamReader reader(sheetXml);
    QStringList cells;
    QString value, type;
    int column = 0;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && reader.name() == QLatin1String("row")) cells.clear();
        else if (reader.isStartElement() && reader.name() == QLatin1String("c")) {
            const QString ref = reader.attributes().value("r").toString();
            type = reader.attributes().value("t").toString();
            value.clear(); column = 0;
            for (QChar ch : ref) { if (!ch.isLetter()) break; column = column * 26 + ch.toUpper().unicode() - 'A' + 1; }
            column = qMax(0, column - 1);
        } else if (reader.isStartElement() && (reader.name() == QLatin1String("t") || reader.name() == QLatin1String("v"))) value += reader.readElementText();
        else if (reader.isEndElement() && reader.name() == QLatin1String("c")) {
            if (type == QLatin1String("s")) value = sharedStrings.value(value.toInt());
            while (cells.size() <= column) cells.append(QString());
            cells[column] = value.trimmed();
        } else if (reader.isEndElement() && reader.name() == QLatin1String("row")) rows.append(cells);
    }
    if (reader.hasError()) { *error = QStringLiteral("工作表格式错误。"); return {}; }
    return rows;
}
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);
    if (!QCoreApplication::applicationVersion().isEmpty()) {
        const QString versionText = QStringLiteral("版本 V%1").arg(QCoreApplication::applicationVersion());
        ui->label_11->setText(versionText);
        ui->label_wh_version->setText(versionText);
    }
    ui->tabWidget->setTabText(0, QStringLiteral("散货模式"));
    ui->tabWidget->setTabText(1, QStringLiteral("分仓模式（五箱轮转）"));

    applyIndustrialStyle();
    const QString desktopPath = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (!desktopPath.isEmpty())
        QDir::setCurrent(desktopPath);

    setWindowTitle(QStringLiteral("扫码入库"));
    ui->label_8->setText(QStringLiteral("装箱明细"));
    ui->label_18->setText(QStringLiteral("计划进度"));
    ui->label_7->setText(QStringLiteral("最近扫描"));
    ui->label_6->clear();
    ui->label_wh_current->clear();
    ui->label_5->setText(QStringLiteral("扫描商品 FNSKU"));
    ui->label_10->setText(QStringLiteral("当前箱号"));
    ui->label_9->setText(QStringLiteral("添加箱号"));
    ui->pushButton_3->setText(QStringLiteral("上一箱"));
    ui->pushButton_4->setText(QStringLiteral("下一箱"));
    ui->pushButton_5->setText(QStringLiteral("创建箱号"));
    ui->textEdit_2->setReadOnly(true);
    ui->textEdit_wh_box->setReadOnly(true);
    QFont boxFont = ui->textEdit_2->font();
    boxFont.setPointSize(40);
    ui->textEdit_2->setFont(boxFont);
    QFont warehouseBoxFont = ui->textEdit_wh_box->font();
    warehouseBoxFont.setPointSize(18);
    warehouseBoxFont.setBold(true);
    ui->textEdit_wh_box->setFont(warehouseBoxFont);
    ui->textEdit->setPlaceholderText(QStringLiteral("请扫描10位FNSKU"));
    ui->textEdit_wh_scan->setPlaceholderText(
        QStringLiteral("扫描10位FNSKU · 自动轮转五箱"));
    ui->lineEdit->setPlaceholderText(QStringLiteral("输入箱号"));
    ui->lineEdit_wh_box->setPlaceholderText(
        QStringLiteral("扫描1个箱号，或一次输入多个箱号"));
    ui->lineEdit_wh_box->hide();
    ui->label_wh_add_box->hide();
    ui->label_wh_add_box->setText(QStringLiteral("每组固定 5 箱 · 整组创建"));
    ui->pushButton_wh_create->setText(QStringLiteral("创建一组（5个箱子）"));
    ui->pushButton_wh_prev->hide();
    ui->pushButton_wh_next->hide();
    ui->sealSizeCombo->setCurrentIndex(-1);
    ui->sealWeightInput->setButtonSymbols(QAbstractSpinBox::NoButtons);
    new SelectWeightOnEntryFilter(ui->sealWeightInput);

    const auto oldChildren = ui->scrollAreaWidgetContents->findChildren<QWidget *>(
        QString(), Qt::FindDirectChildrenOnly);
    for (QWidget *child : oldChildren)
        delete child;
    historyLayout = new QVBoxLayout(ui->scrollAreaWidgetContents);
    historyLayout->setContentsMargins(8, 8, 8, 8);
    historyLayout->setSpacing(8);
    historyLayout->setSizeConstraint(QLayout::SetMinimumSize);
    historyLayout->addStretch();

    const auto oldWarehouseChildren = ui->scrollAreaWidgetContents_wh_history->findChildren<QWidget *>(
        QString(), Qt::FindDirectChildrenOnly);
    for (QWidget *child : oldWarehouseChildren)
        delete child;
    warehouseHistoryLayout = new QVBoxLayout(ui->scrollAreaWidgetContents_wh_history);
    warehouseHistoryLayout->setContentsMargins(8, 8, 8, 8);
    warehouseHistoryLayout->setSpacing(8);
    warehouseHistoryLayout->setSizeConstraint(QLayout::SetMinimumSize);
    warehouseHistoryLayout->addStretch();

    const auto oldPlanChildren = ui->scrollAreaWidgetContents_2->findChildren<QWidget *>(
        QString(), Qt::FindDirectChildrenOnly);
    for (QWidget *child : oldPlanChildren)
        delete child;
    packingPlanLayout = new QVBoxLayout(ui->scrollAreaWidgetContents_2);
    packingPlanLayout->setContentsMargins(8, 8, 8, 8);
    packingPlanLayout->setSpacing(8);
    packingPlanLayout->addStretch();

    const auto oldWarehousePlanChildren = ui->scrollAreaWidgetContents_wh_plan->findChildren<QWidget *>(
        QString(), Qt::FindDirectChildrenOnly);
    for (QWidget *child : oldWarehousePlanChildren)
        delete child;
    warehousePackingPlanLayout = new QVBoxLayout(ui->scrollAreaWidgetContents_wh_plan);
    warehousePackingPlanLayout->setContentsMargins(8, 8, 8, 8);
    warehousePackingPlanLayout->setSpacing(8);
    warehousePackingPlanLayout->addStretch();

    connect(ui->pushButton_5, &QPushButton::clicked, this, &MainWindow::createBox);
    connect(ui->lineEdit, &QLineEdit::returnPressed, this, &MainWindow::createBox);
    connect(ui->sealBoxButton, &QPushButton::clicked, this, &MainWindow::sealCurrentBox);
    connect(ui->pushButton_3, &QPushButton::clicked, this, [this] { switchBox(-1); });
    connect(ui->pushButton_4, &QPushButton::clicked, this, [this] { switchBox(1); });
    connect(ui->textEdit, &QTextEdit::textChanged, this, &MainWindow::processScanInput);
    connect(ui->pushButton_6, &QPushButton::clicked, this, &MainWindow::exportUnifiedPackingList);
    connect(ui->pushButton_clear_data, &QPushButton::clicked,
            this, &MainWindow::confirmClearPackingData);
    connect(ui->pushButton_7, &QPushButton::clicked, this, &MainWindow::loadPackingList);
    connect(ui->pushButton, &QPushButton::clicked, this, &MainWindow::importUnifiedPackingPlan);
    connect(ui->pushButton_12, &QPushButton::clicked, this, &MainWindow::exportPackingPlanTemplate);
    connect(ui->pushButton_wh_create, &QPushButton::clicked, this, &MainWindow::createBox);
    connect(ui->lineEdit_wh_box, &QLineEdit::returnPressed, this, &MainWindow::createBox);
    connect(ui->pushButton_wh_prev, &QPushButton::clicked, this, [this] { switchBox(-1); });
    connect(ui->pushButton_wh_next, &QPushButton::clicked, this, [this] { switchBox(1); });
    connect(ui->textEdit_wh_scan, &QTextEdit::textChanged, this, &MainWindow::processScanInput);
    connect(ui->pushButton_wh_export_list, &QPushButton::clicked, this, &MainWindow::exportUnifiedPackingList);
    connect(ui->pushButton_wh_clear_data, &QPushButton::clicked,
            this, &MainWindow::confirmClearPackingData);
    connect(ui->pushButton_wh_load_list, &QPushButton::clicked, this, &MainWindow::loadPackingList);
    connect(ui->pushButton_wh_import_plan, &QPushButton::clicked, this, &MainWindow::importUnifiedPackingPlan);
    connect(ui->pushButton_wh_export_template, &QPushButton::clicked, this, &MainWindow::exportPackingPlanTemplate);
    connect(ui->pushButton_wh_update_index, &QPushButton::clicked, this, &MainWindow::on_pushButton_8_clicked);
    connect(ui->pushButton_wh_open_index, &QPushButton::clicked, this, &MainWindow::on_pushButton_9_clicked);
    connect(ui->tabWidget, &QTabWidget::currentChanged, this, &MainWindow::setPackingMode);
    connect(ui->completeBoxButton, &QPushButton::clicked, this, &MainWindow::completeWarehouseGroup);
    connect(ui->pushButton_2, &QPushButton::clicked, this, &MainWindow::configureLingxingIndex);
    connect(ui->pushButton_wh_token, &QPushButton::clicked, this, &MainWindow::configureLingxingIndex);
    loadProductIndexXlsx();
    updateIndexUi(productIndex.size());
    restoreSessionState();
    if (records.isEmpty()) { rebuildHistory(); rebuildPackingPlan(); }
    updateModeUi();
    focusPackingInput();
}

MainWindow::~MainWindow()
{
    if (indexProcess) {
        indexProcess->disconnect(this);
        indexProcess->kill();
        indexProcess->waitForFinished(1000);
    }
    saveSessionState();
    delete ui;
}

QVBoxLayout *MainWindow::activeHistoryLayout() const
{
    return packingMode == PackingMode::Warehouse ? warehouseHistoryLayout : historyLayout;
}

QVBoxLayout *MainWindow::activePackingPlanLayout() const
{
    return packingMode == PackingMode::Warehouse ? warehousePackingPlanLayout : packingPlanLayout;
}

QWidget *MainWindow::activeHistoryContents() const
{
    return packingMode == PackingMode::Warehouse
        ? ui->scrollAreaWidgetContents_wh_history : ui->scrollAreaWidgetContents;
}

QWidget *MainWindow::activePackingPlanContents() const
{
    return packingMode == PackingMode::Warehouse
        ? ui->scrollAreaWidgetContents_wh_plan : ui->scrollAreaWidgetContents_2;
}

QScrollArea *MainWindow::activeHistoryScrollArea() const
{
    return packingMode == PackingMode::Warehouse ? ui->scrollArea_wh_history : ui->scrollArea;
}

QScrollArea *MainWindow::activePackingPlanScrollArea() const
{
    return packingMode == PackingMode::Warehouse ? ui->scrollArea_wh_plan : ui->scrollArea_2;
}

QTextEdit *MainWindow::activeScanInput() const
{
    return packingMode == PackingMode::Warehouse ? ui->textEdit_wh_scan : ui->textEdit;
}

QTextEdit *MainWindow::activeBoxDisplay() const
{
    return packingMode == PackingMode::Warehouse ? ui->textEdit_wh_box : ui->textEdit_2;
}

QLineEdit *MainWindow::activeBoxInput() const
{
    return packingMode == PackingMode::Warehouse ? ui->lineEdit_wh_box : ui->lineEdit;
}

QLabel *MainWindow::activeCurrentScanLabel() const
{
    return packingMode == PackingMode::Warehouse ? ui->label_wh_current : ui->label_6;
}

void MainWindow::updateIndexUi(int count)
{
    const QString value = QString::number(count);
    ui->label_13->setText(value);
    ui->label_wh_index_count->setText(value);
}

void MainWindow::setIndexSyncUi(bool syncing, const QString &text)
{
    const QString buttonText = text.isEmpty() ? QStringLiteral("更新索引表") : text;
    ui->pushButton_8->setEnabled(!syncing);
    ui->pushButton_wh_update_index->setEnabled(!syncing);
    ui->pushButton_2->setEnabled(!syncing);
    ui->pushButton_wh_token->setEnabled(!syncing);
    ui->pushButton_8->setText(buttonText);
    ui->pushButton_wh_update_index->setText(buttonText);
}

void MainWindow::applyIndustrialStyle()
{
    setMinimumSize(1120, 760);
    resize(1480, 920);
    ui->gridLayout->setColumnStretch(1, 4);
    ui->gridLayout->setColumnStretch(2, 7);
    ui->gridLayout->setColumnStretch(3, 3);
    ui->horizontalLayout_wh->setStretch(0, 4);
    ui->horizontalLayout_wh->setStretch(1, 5);
    ui->horizontalLayout_wh->setStretch(2, 3);
    ui->horizontalLayout_8->setStretch(0, 4);
    ui->horizontalLayout_8->setStretch(1, 3);
    ui->horizontalLayout_wh_overview->setStretch(0, 2);
    ui->horizontalLayout_wh_overview->setStretch(1, 1);
    ui->verticalLayout_wh_sidebar->setSpacing(4);
    // Keep controls at their readable sizes on smaller screens; let the
    // sidebar scroll instead of squeezing the five-box map over its buttons.
    ui->horizontalLayout_wh->removeItem(ui->verticalLayout_wh_sidebar);
    auto *sidebar = new QWidget(ui->tab_2);
    sidebar->setLayout(ui->verticalLayout_wh_sidebar);
    ui->verticalLayout_wh_sidebar->setSizeConstraint(QLayout::SetMinimumSize);
    auto *sidebarScroll = new QScrollArea(ui->tab_2);
    sidebarScroll->setObjectName(QStringLiteral("warehouseSidebarScroll"));
    sidebarScroll->setWidgetResizable(true);
    sidebarScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sidebarScroll->setFrameShape(QFrame::NoFrame);
    sidebarScroll->setWidget(sidebar);
    sidebarScroll->setStyleSheet(QStringLiteral("QScrollArea#warehouseSidebarScroll { border:none; background:transparent; }"));
    ui->horizontalLayout_wh->addWidget(sidebarScroll, 3);
    ui->gridLayout->removeItem(ui->verticalLayout);
    auto *looseSidebar = new QWidget(ui->tab);
    looseSidebar->setLayout(ui->verticalLayout);
    ui->verticalLayout->setContentsMargins(0, 0, 0, 0);
    ui->verticalLayout->setSpacing(4);
    ui->verticalLayout->setSizeConstraint(QLayout::SetMinimumSize);
    auto *looseSidebarScroll = new QScrollArea(ui->tab);
    looseSidebarScroll->setObjectName(QStringLiteral("looseSidebarScroll"));
    looseSidebarScroll->setWidgetResizable(true);
    looseSidebarScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    looseSidebarScroll->setFrameShape(QFrame::NoFrame);
    looseSidebarScroll->setWidget(looseSidebar);
    looseSidebarScroll->setStyleSheet(QStringLiteral("QScrollArea#looseSidebarScroll { border:none; background:transparent; }"));
    ui->gridLayout->addWidget(looseSidebarScroll, 0, 3);
    for (QPushButton *button : {ui->pushButton_3, ui->pushButton_4})
        button->setStyleSheet(QStringLiteral("padding:6px 4px; font-size:13px;"));
    ui->openGLWidget->hide();
    sidebar->setObjectName(QStringLiteral("operationPanel"));
    looseSidebar->setObjectName(QStringLiteral("operationPanel"));
    sidebar->setAttribute(Qt::WA_StyledBackground, true);
    looseSidebar->setAttribute(Qt::WA_StyledBackground, true);
    clearPackingPlanButton = new QPushButton(QStringLiteral("清除装箱计划"), looseSidebar);
    clearPackingPlanButton->setObjectName(QStringLiteral("clearPackingPlanButton"));
    warehouseClearPackingPlanButton = new QPushButton(QStringLiteral("清除装箱计划"), sidebar);
    warehouseClearPackingPlanButton->setObjectName(QStringLiteral("warehouseClearPackingPlanButton"));
    for (auto *button : {clearPackingPlanButton, warehouseClearPackingPlanButton}) {
        button->setProperty("compactAction", true);
        button->setToolTip(QStringLiteral("清除当前计划，保留装箱记录"));
        connect(button, &QPushButton::clicked, this, &MainWindow::confirmClearPackingPlan);
    }
    const auto arrangeActions = [](QVBoxLayout *layout, const QList<QPushButton *> &files,
                                   const QList<QPushButton *> &settings, QPushButton *clearPlan, QPushButton *clearData) {
        for (QPushButton *button : files + settings) layout->removeWidget(button);
        layout->removeWidget(clearData);
        for (int i = layout->count() - 1; i >= 0; --i) {
            if (layout->itemAt(i)->spacerItem()) delete layout->takeAt(i);
        }
        layout->setContentsMargins(12, 12, 12, 12);
        layout->setSpacing(8);
        int insertion = qMax(0, layout->count() - 2);
        const auto section = [&](const QString &name, const QList<QPushButton *> &buttons) {
            auto *caption = new QLabel(name, layout->parentWidget());
            caption->setObjectName(QStringLiteral("sectionCaption"));
            layout->insertWidget(insertion++, caption);
            auto *grid = new QGridLayout;
            grid->setSpacing(6);
            for (int i = 0; i < buttons.size(); ++i) grid->addWidget(buttons.at(i), i / 2, i % 2);
            grid->setColumnStretch(0, 1); grid->setColumnStretch(1, 1);
            layout->insertLayout(insertion++, grid);
            return grid;
        };
        auto *fileGrid = section(QStringLiteral("装箱文件"), files);
        fileGrid->addWidget(clearPlan, fileGrid->rowCount(), 0, 1, 2);
        section(QStringLiteral("数据与设置"), settings);
        layout->insertWidget(insertion++, clearData);
        for (const auto &button : files + settings) {
            button->setToolTip(button->text());
            button->setProperty("compactAction", true);
        }
        files.at(0)->setText(QStringLiteral("导入计划"));
        files.at(1)->setText(QStringLiteral("计划模板"));
        files.at(2)->setText(QStringLiteral("加载装箱单"));
        files.at(3)->setText(QStringLiteral("导出装箱单"));
        settings.at(2)->setText(QStringLiteral("领星配置"));
        clearData->setText(QStringLiteral("清空装箱数据"));
    };
    arrangeActions(ui->verticalLayout,
        {ui->pushButton, ui->pushButton_12, ui->pushButton_7, ui->pushButton_6},
        {ui->pushButton_8, ui->pushButton_9, ui->pushButton_2}, clearPackingPlanButton, ui->pushButton_clear_data);
    arrangeActions(ui->verticalLayout_wh_sidebar,
        {ui->pushButton_wh_import_plan, ui->pushButton_wh_export_template, ui->pushButton_wh_load_list, ui->pushButton_wh_export_list},
        {ui->pushButton_wh_update_index, ui->pushButton_wh_open_index, ui->pushButton_wh_token}, warehouseClearPackingPlanButton, ui->pushButton_wh_clear_data);
    ui->gridLayout_2->setContentsMargins(16, 12, 16, 12);
    ui->gridLayout_2->setVerticalSpacing(12);
    ui->gridLayout_2->removeWidget(ui->tabWidget);
    auto *header = new QWidget(ui->centralwidget);
    header->setObjectName(QStringLiteral("workspaceHeader"));
    header->setAttribute(Qt::WA_StyledBackground, true);
    auto *headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(18, 12, 18, 12);
    auto *heading = new QVBoxLayout;
    heading->setSpacing(2);
    auto *title = new QLabel(QStringLiteral("扫码装箱"), header);
    title->setObjectName(QStringLiteral("workspaceTitle"));
    auto *subtitle = new QLabel(QStringLiteral("散货装箱 / 五箱分仓"), header);
    subtitle->setObjectName(QStringLiteral("workspaceSubtitle"));
    heading->addWidget(title); heading->addWidget(subtitle);
    headerLayout->addLayout(heading);
    headerLayout->addStretch();
    auto *summary = new QLabel(header);
    summary->setObjectName(QStringLiteral("workspaceSummary"));
    headerLayout->addWidget(summary);
    auto *version = new QLabel(ui->label_11->text().remove(QStringLiteral("版本 ")), header);
    version->setObjectName(QStringLiteral("versionBadge"));
    headerLayout->addSpacing(12); headerLayout->addWidget(version);
    ui->gridLayout_2->addWidget(header, 0, 0);
    ui->gridLayout_2->addWidget(ui->tabWidget, 1, 0);
    ui->gridLayout_2->setRowStretch(1, 1);
    ui->gridLayout->setContentsMargins(0, 8, 0, 0);
    ui->gridLayout->setHorizontalSpacing(12);
    ui->horizontalLayout_wh->setContentsMargins(0, 8, 0, 0);
    ui->horizontalLayout_wh->setSpacing(12);
    ui->horizontalLayout_8->setSpacing(12);
    ui->horizontalLayout_wh_overview->setSpacing(12);
    ui->verticalLayout_7->setSpacing(8);
    ui->verticalLayout_7->setStretch(0, 0);
    ui->verticalLayout_7->setStretch(1, 0);
    ui->verticalLayout_7->setStretch(2, 1);
    ui->verticalLayout_7->setStretch(3, 0);
    ui->sealBoxPanel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    ui->sealBoxTitle->setText(QStringLiteral("称重封箱"));


    setStyleSheet(QStringLiteral(R"(
        QWidget { font-family:"Microsoft YaHei UI"; font-size:13px; color:#334155; }
        QMainWindow, QWidget#centralwidget { background:#f3f6fb; }
        QWidget#workspaceHeader { background:white; border:1px solid #e2e8f0; border-radius:12px; }
        QLabel#workspaceTitle { color:#172b4d; font-size:23px; font-weight:700; }
        QLabel#workspaceSubtitle { color:#94a3b8; font-size:12px; }
        QLabel#workspaceSummary { color:#64748b; font-size:13px; }
        QLabel#versionBadge { color:#52647c; background:#f1f5f9; border-radius:6px; padding:6px 10px; font-size:12px; }
        QTabWidget::pane { border:none; background:transparent; }
        QTabBar::tab { background:transparent; color:#64748b; border:none; border-radius:7px; padding:9px 20px; margin-right:6px; font-weight:600; }
        QTabBar::tab:selected { background:#2563eb; color:white; }
        QTabBar::tab:!selected:hover { background:#e7edf7; color:#1e40af; }
        QLabel#label_8, QLabel#label_18, QLabel#label_7, QLabel#label_5,
        QLabel#label_10, QLabel#label_9, QLabel#label_wh_history,
        QLabel#label_wh_plan_title, QLabel#label_wh_current_title,
        QLabel#label_wh_scan_title, QLabel#label_wh_box_title, QLabel#label_wh_add_box {
            color:#1e293b; font-size:15px; font-weight:700; padding:3px 2px 7px 2px;
        }
        QScrollArea { background:#f7f9fc; border:1px solid #e2e8f0; border-radius:10px; }
        QScrollArea > QWidget > QWidget { background:#f7f9fc; }
        QScrollBar:vertical { width:10px; background:transparent; margin:2px; }
        QScrollBar::handle:vertical { background:#c3cedd; min-height:36px; border-radius:3px; }
        QScrollBar::handle:vertical:hover { background:#94a3b8; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height:0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background:none; }
        QScrollBar:horizontal { height:9px; background:transparent; }
        QScrollBar::handle:horizontal { background:#c3cedd; min-width:36px; border-radius:3px; }
        QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width:0; }
        QTextEdit, QLineEdit, QDoubleSpinBox, QComboBox {
            background:white; border:1px solid #cfd9e6; border-radius:7px; padding:8px;
            selection-background-color:#2563eb; font-size:14px;
        }
        QTextEdit:focus, QLineEdit:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color:#2563eb; }
        QTextEdit:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color:#94a3b8; background:#f4f6f9; border-color:#e2e8f0; }
        QTextEdit#textEdit, QTextEdit#textEdit_wh_scan { font-size:21px; font-weight:600; color:#1e40af; }
        QTextEdit#textEdit_2 { background:#eff6ff; border:1px solid #c7dcfc; color:#1d4ed8; font-size:36px; font-weight:700; }
        QTextEdit#textEdit_wh_box { background:#eff6ff; border:1px solid #c7dcfc; color:#1d4ed8; font-size:16px; font-weight:600; }
        QLabel#label_6 { background:white; border:1px solid #dce5ef; border-radius:10px; color:#24446d; font-size:26px; font-weight:700; padding:16px; min-height:92px; }
        QLabel#label_wh_current { background:white; border:1px solid #c7dcfc; border-radius:12px; color:#1e40af; font-size:24px; font-weight:700; padding:16px; min-height:160px; }
        QPushButton { background:white; color:#405672; border:1px solid #d9e2ed; border-radius:7px; padding:7px 10px; min-height:24px; font-size:13px; font-weight:600; }
        QPushButton:hover { background:#f0f5ff; border-color:#aac4ed; color:#1d4ed8; }
        QPushButton:pressed { background:#e3edff; }
        QPushButton:disabled { background:#f1f5f9; color:#a3afbf; border-color:#e2e8f0; }
        QPushButton[compactAction="true"] { font-size:12px; padding:6px 4px; min-height:25px; }
        QPushButton#pushButton_5, QPushButton#pushButton_6, QPushButton#pushButton_wh_create, QPushButton#pushButton_wh_export_list {
            background:#2563eb; color:white; border-color:#2563eb;
        }
        QPushButton#pushButton_5:hover, QPushButton#pushButton_6:hover, QPushButton#pushButton_wh_create:hover, QPushButton#pushButton_wh_export_list:hover { background:#1d4ed8; }
        QPushButton#pushButton_wh_create:disabled { background:#dce6f6; color:#8d9fba; border-color:#dce6f6; }
        QPushButton#pushButton_3, QPushButton#pushButton_4 { background:#f1f5fc; border:none; color:#526d92; }
        QWidget#operationPanel { background:white; border:1px solid #e2e8f0; border-radius:11px; }
        QLabel#sectionCaption { color:#94a3b8; font-size:12px; padding:8px 0 2px 0; }
        QWidget#warehouseModePanel { background:transparent; border:none; }
        QLabel#modeStatusLabel { color:#52647c; font-size:13px; font-weight:500; padding:0; }
        QPushButton#completeBoxButton, QPushButton#sealBoxButton { background:#059669; color:white; border:1px solid #059669; min-height:28px; }
        QPushButton#completeBoxButton:hover, QPushButton#sealBoxButton:hover { background:#047857; border-color:#047857; }
        QPushButton#completeBoxButton:disabled, QPushButton#sealBoxButton:disabled { background:#edf1f6; color:#9aa8b8; border-color:#e2e8f0; }
        QPushButton#pushButton_clear_data, QPushButton#pushButton_wh_clear_data { color:#dc5662; background:#fff8f8; border-color:#f4d9de; font-size:12px; }
        QPushButton#pushButton_clear_data:hover, QPushButton#pushButton_wh_clear_data:hover { color:#be123c; background:#fff1f2; }
        QLabel#label_12, QLabel#label_wh_index_title { color:#94a3b8; font-size:11px; padding-top:4px; }
        QLabel#label_13, QLabel#label_wh_index_count { color:#059669; font-size:15px; font-weight:700; }
        QLabel#label_11, QLabel#label_wh_version { color:#a4afbf; font-size:11px; padding-top:4px; }
        QWidget#sealBoxPanel { background:white; border:1px solid #dce5ef; border-radius:11px; }
        QLabel#sealBoxTitle { color:#1e293b; font-size:19px; font-weight:700; }
        QLabel#sealBoxStatus { color:#52647c; font-size:15px; }
        QLabel#sealBoxMessage { color:#8a99ac; font-size:11px; }
        QLabel#sealWeightLabel, QLabel#sealSizeLabel { color:#52647c; font-size:15px; }
        QDoubleSpinBox#sealWeightInput, QComboBox#sealSizeCombo { min-height:28px; font-size:18px; }
        QComboBox::drop-down { border:none; width:23px; }
    )"));

    ui->textEdit->setMinimumHeight(86);
    ui->textEdit->setMaximumHeight(130);
    ui->textEdit_wh_scan->setMinimumHeight(86);
    ui->textEdit_wh_scan->setMaximumHeight(100);
    ui->lineEdit->setMinimumHeight(38);
    ui->lineEdit_wh_box->setMinimumHeight(44);
    ui->textEdit_2->setFixedHeight(112);
    ui->textEdit_wh_box->setFixedHeight(168);
    ui->modeStatusLabel->setMinimumHeight(72);
    ui->scrollArea_wh_history->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui->label_6->setAlignment(Qt::AlignCenter);
    ui->label_6->setWordWrap(true);
    ui->label_wh_current->setAlignment(Qt::AlignCenter);
    ui->label_wh_current->setWordWrap(true);
    ui->label_11->setAlignment(Qt::AlignCenter);
    ui->label_wh_version->setAlignment(Qt::AlignCenter);
}

void MainWindow::setPackingMode(int index)
{
    const PackingMode requested = index == 1 ? PackingMode::Warehouse : PackingMode::Loose;
    if (requested == packingMode)
        return;

    if (!records.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("无法切换模式"),
            QStringLiteral("当前已有扫码数据，请先输出装箱单，再切换装箱模式。"));
        updateModeUi();
        QTimer::singleShot(0, this, [this] { focusPackingInput(); });
        return;
    }
    if (!boxes.isEmpty() || !warehouseGroups.isEmpty()) {
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this, QStringLiteral("切换装箱模式"),
            QStringLiteral("当前已经准备了箱号。切换模式会清空这些箱号，是否继续？"),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes) {
            updateModeUi();
            QTimer::singleShot(0, this, [this] { focusPackingInput(); });
            return;
        }
    }
    // Empty box numbers can be safely discarded when changing workflows.
    boxes.clear();
    sealedBoxes.clear();
    reopenedBoxes.clear();
    sealEditingBox.clear();
    currentBoxIndex = -1;
    warehouseGroups.clear();
    expandedWarehouseGroups.clear();
    collapsedWarehouseGroups.clear();
    packingMode = requested;
    ui->textEdit_2->clear();
    ui->textEdit_wh_box->clear();
    ui->label_6->clear();
    ui->label_wh_current->clear();
    rebuildHistory();
    rebuildPackingPlan();
    updateModeUi();
    saveSessionState();
    QTimer::singleShot(0, this, [this] { focusPackingInput(); });
}

MainWindow::WarehouseGroup *MainWindow::warehouseGroupForBox(const QString &box)
{
    for (WarehouseGroup &group : warehouseGroups) {
        if (group.boxIds.contains(box))
            return &group;
    }
    return nullptr;
}

const MainWindow::WarehouseGroup *MainWindow::warehouseGroupForBox(const QString &box) const
{
    for (const WarehouseGroup &group : warehouseGroups) {
        if (group.boxIds.contains(box))
            return &group;
    }
    return nullptr;
}

MainWindow::WarehouseGroup *MainWindow::openWarehouseGroup()
{
    if (auto *current = warehouseGroupForBox(boxes.value(currentBoxIndex)); current && !current->completed)
        return current;
    for (int i = warehouseGroups.size() - 1; i >= 0; --i) {
        if (!warehouseGroups[i].completed)
            return &warehouseGroups[i];
    }
    return nullptr;
}

const MainWindow::WarehouseGroup *MainWindow::openWarehouseGroup() const
{
    if (const auto *current = warehouseGroupForBox(boxes.value(currentBoxIndex)); current && !current->completed)
        return current;
    for (int i = warehouseGroups.size() - 1; i >= 0; --i) {
        if (!warehouseGroups.at(i).completed)
            return &warehouseGroups.at(i);
    }
    return nullptr;
}

QHash<QString, int> MainWindow::countsForBox(const QString &box) const
{
    QHash<QString, int> result;
    for (const ScanRecord &record : records) {
        if (record.box == box)
            ++result[record.fnsku.trimmed().toUpper()];
    }
    return result;
}

bool MainWindow::warehouseGroupComplete(const WarehouseGroup &group) const
{
    return group.completed && group.boxIds.size() == 5
        && warehouseMismatchText(group).isEmpty();
}

bool MainWindow::warehouseGroupSealed(const WarehouseGroup &group) const
{
    if (group.boxIds.size() != 5)
        return false;
    for (const QString &box : group.boxIds) {
        if (!sealedBoxes.contains(box))
            return false;
    }
    return true;
}

bool MainWindow::isWarehouseBoxLocked(const QString &box) const
{
    const WarehouseGroup *group = warehouseGroupForBox(box);
    return group && group->completed;
}

QString MainWindow::warehouseMismatchText(const WarehouseGroup &group) const
{
    if (group.boxIds.size() != 5)
        return QStringLiteral("本组尚未准备齐5个箱子");

    QSet<QString> uniqueBoxes;
    for (const QString &boxValue : group.boxIds) {
        const QString box = boxValue.trimmed();
        if (box.isEmpty())
            return QStringLiteral("本组存在空箱号");
        if (uniqueBoxes.contains(box))
            return QStringLiteral("本组箱号重复：%1").arg(box);
        uniqueBoxes.insert(box);
    }

    QVector<QHash<QString, int>> boxCounts;
    QSet<QString> fnskus;
    for (const QString &box : group.boxIds) {
        const QHash<QString, int> counts = countsForBox(box);
        boxCounts.append(counts);
        for (auto it = counts.constBegin(); it != counts.constEnd(); ++it)
            fnskus.insert(it.key());
    }
    if (fnskus.isEmpty())
        return QStringLiteral("本组暂无扫码数据");

    QStringList differences;
    for (const QString &fnsku : std::as_const(fnskus)) {
        QStringList quantities;
        int minimum = std::numeric_limits<int>::max();
        int maximum = 0;
        for (const QHash<QString, int> &counts : std::as_const(boxCounts)) {
            const int quantity = counts.value(fnsku);
            quantities.append(QString::number(quantity));
            minimum = qMin(minimum, quantity);
            maximum = qMax(maximum, quantity);
        }
        if (minimum != maximum) {
            const ProductIndexRecord product = productIndex.value(fnsku);
            const QString sku = !product.msku.trimmed().isEmpty()
                ? product.msku.trimmed()
                : (!product.sku.trimmed().isEmpty() ? product.sku.trimmed() : fnsku);
            differences.append(QStringLiteral("%1：五箱数量 %2")
                .arg(sku, quantities.join(QStringLiteral(" / "))));
        }
    }
    return differences.join(QLatin1Char('\n'));
}

bool MainWindow::validateWarehousePlan(const QVector<PackingPlanItem> &plan, QString *message) const
{
    QHash<QString, int> totals;
    QHash<QString, QString> displayNames;
    for (const PackingPlanItem &item : plan) {
        QString key = item.fnsku.trimmed().toUpper();
        if (key.isEmpty())
            key = item.sku.trimmed().toUpper();
        if (key.isEmpty())
            continue;
        totals[key] += item.plannedQuantity;
        if (!displayNames.contains(key))
            displayNames.insert(key, item.sku.trimmed().isEmpty() ? key : item.sku.trimmed());
    }

    QStringList invalid;
    for (auto it = totals.constBegin(); it != totals.constEnd(); ++it) {
        if (it.value() % 5 != 0)
            invalid.append(QStringLiteral("%1（计划 %2）").arg(displayNames.value(it.key())).arg(it.value()));
    }
    if (invalid.isEmpty())
        return true;
    if (message) {
        *message = QStringLiteral("分仓模式要求每款计划总数能平均分到5个箱子（必须为5的倍数）。以下商品不符合：\n%1")
            .arg(invalid.mid(0, 12).join(QLatin1Char('\n')));
    }
    return false;
}

void MainWindow::updateModeUi()
{
    if (!ui->tabWidget || !ui->modeStatusLabel || !ui->completeBoxButton)
        return;
    const int targetTab = packingMode == PackingMode::Warehouse ? 1 : 0;
    {
        QSignalBlocker blocker(ui->tabWidget);
        ui->tabWidget->setCurrentIndex(targetTab);
    }

    const bool warehouse = packingMode == PackingMode::Warehouse;
    const QString currentBox = boxes.value(currentBoxIndex);
    for (QWidget *card : findChildren<QWidget *>(QStringLiteral("boxCard"))) {
        const bool current = card->property("boxNumber").toString() == currentBox;
        if (card->property("current").toBool() == current)
            continue;
        card->setProperty("current", current);
        card->style()->unpolish(card);
        card->style()->polish(card);
        card->update();
    }
    if (auto *summary = findChild<QLabel *>(QStringLiteral("workspaceSummary"))) {
        summary->setText(warehouse
            ? QStringLiteral("%1 组  ·  %2 箱  ·  %3 件").arg(warehouseGroups.size()).arg(boxes.size()).arg(records.size())
            : QStringLiteral("%1 箱  ·  %2 件  ·  %3 箱已封箱").arg(boxes.size()).arg(records.size()).arg(sealedBoxes.size()));
    }
    setWindowTitle(warehouse
        ? QStringLiteral("扫码入库 - 分仓模式（五箱轮转）")
        : QStringLiteral("扫码入库 - 散货模式"));

    if (!warehouse) {
        if (ui->label_6->text().isEmpty()) ui->label_6->setText(QStringLiteral("等待扫描商品"));
        updateSealUi();
        return;
    }

    const WarehouseGroup *open = openWarehouseGroup();
    const bool ready = open && open->boxIds.size() == 5;
    ui->pushButton_wh_create->setEnabled(!ready);
    ui->pushButton_wh_create->setText(open && !ready
        ? QStringLiteral("补齐旧组（共5箱）") : QStringLiteral("创建一组（5个箱子）"));
    ui->pushButton_wh_create->setToolTip(ready
        ? QStringLiteral("请先完成当前组的五箱校验，再创建下一组。") : QString());
    ui->textEdit_wh_scan->setEnabled(ready);
    WarehouseGroup *group = openWarehouseGroup();
    if (!group && !warehouseGroups.isEmpty())
        group = &warehouseGroups.last();
    if (!group) {
        ui->modeStatusLabel->setText(QStringLiteral("尚未创建分仓组\n点击“创建一组”，一次准备5个箱子。"));
        ui->completeBoxButton->setText(QStringLiteral("校验五箱并填写封箱信息"));
        ui->completeBoxButton->setEnabled(false);
        ui->textEdit_wh_box->clear();
        ui->label_wh_current->setText(QStringLiteral("先创建一组，再开始扫码\n每组固定5个箱子"));
        return;
    }

    int total = 0;
    for (const QString &box : group->boxIds) {
        const QHash<QString, int> counts = countsForBox(box);
        for (int quantity : counts)
            total += quantity;
    }
    QString latestFnsku;
    QString latestTargetBox;
    for (int i = records.size() - 1; i >= 0; --i) {
        if (records.at(i).warehouseGroup == group->number) {
            latestFnsku = records.at(i).fnsku.trimmed().toUpper();
            latestTargetBox = records.at(i).box;
            break;
        }
    }
    QString status = QStringLiteral("第 %1 组 · %2\n%3 / 5 箱 · 本组已装 %4 件")
        .arg(group->number)
        .arg(group->completed
            ? (warehouseGroupSealed(*group) ? QStringLiteral("整组已封箱") : QStringLiteral("校验通过 · 待补录箱重"))
            : QStringLiteral("装箱中"))
        .arg(group->boxIds.size()).arg(total);
    if (!group->boxIds.isEmpty()) {
        QStringList boxMap;
        for (int slot = 0; slot < group->boxIds.size(); ++slot) {
            const QString box = group->boxIds.at(slot);
            const bool current = !latestTargetBox.isEmpty() && latestTargetBox == box;
            boxMap.append(QStringLiteral("%1 %2号位  %3")
                .arg(current ? QStringLiteral("▶") : QStringLiteral(" "))
                .arg(slot + 1).arg(box));
        }
        ui->textEdit_wh_box->setPlainText(boxMap.join(QLatin1Char('\n')));
        ui->textEdit_wh_box->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    } else {
        ui->textEdit_wh_box->clear();
    }
    if (!latestFnsku.isEmpty() && group->boxIds.size() == 5) {
        QStringList quantities;
        for (const QString &box : group->boxIds)
            quantities.append(QString::number(countsForBox(box).value(latestFnsku)));
        status += QStringLiteral("\n当前款：%1").arg(quantities.join(QStringLiteral(" / ")));
    }
    ui->modeStatusLabel->setText(status);
    if (ui->label_wh_current->text().isEmpty())
        ui->label_wh_current->setText(group->completed
            ? QStringLiteral("第 %1 组已完成\n五箱商品与数量一致").arg(group->number)
            : QStringLiteral("第 %1 组 · 请扫描商品").arg(group->number));
    ui->completeBoxButton->setText(QStringLiteral("校验五箱并填写封箱信息"));
    ui->completeBoxButton->setEnabled(group->boxIds.size() == 5 && !group->completed && total > 0);
}

void MainWindow::completeWarehouseGroup()
{
    if (packingMode != PackingMode::Warehouse)
        return;
    WarehouseGroup *group = openWarehouseGroup();
    if (!group && !warehouseGroups.isEmpty())
        group = &warehouseGroups.last();
    if (!group)
        return;
    if (group->completed)
        return;
    if (group->boxIds.size() != 5) {
        QMessageBox::warning(this, QStringLiteral("箱号未准备齐"),
            QStringLiteral("本组目前只有 %1 个箱号，请先准备齐5个箱子。")
                .arg(group->boxIds.size()));
        return;
    }

    int total = 0;
    for (const QString &box : group->boxIds) {
        const QHash<QString, int> counts = countsForBox(box);
        for (int quantity : counts)
            total += quantity;
    }
    if (total == 0) {
        QMessageBox::warning(this, QStringLiteral("空组不能完成"),
            QStringLiteral("本组5个箱子都还没有扫码商品。"));
        return;
    }

    const QString mismatch = warehouseMismatchText(*group);
    if (!mismatch.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("五箱数量不一致"),
            QStringLiteral("本组还不能完成。请继续按屏幕上的箱位提示分装：\n%1").arg(mismatch));
        return;
    }

    if (!enterWarehouseSealInfo(*group))
        return;
    expandedWarehouseGroups.remove(group->number);
    collapsedWarehouseGroups.remove(group->number);
    rebuildHistory();
    ui->label_wh_current->setText(QStringLiteral(
        "<div align='center'><span style='font-size:38px;font-weight:900;color:#16833a;'>"
        "第 %1 组已封箱</span><br><span style='font-size:22px;'>五箱校验通过，重量与箱规已保存</span></div>")
        .arg(group->number));
    QMessageBox::information(this, QStringLiteral("分仓组已完成"),
        QStringLiteral("第 %1 组的5个箱子已完成校验和封箱，重量与箱规已保存。")
            .arg(group->number));
    if (const WarehouseGroup *remaining = openWarehouseGroup())
        ui->label_wh_current->setText(QStringLiteral("第 %1 组 · 继续装箱").arg(remaining->number));
    updateModeUi();
    focusPackingInput();
}

void MainWindow::activateWarehouseGroup(int number)
{
    if (packingMode != PackingMode::Warehouse)
        return;
    auto group = std::find_if(warehouseGroups.begin(), warehouseGroups.end(),
                              [number](const WarehouseGroup &candidate) { return candidate.number == number; });
    if (group == warehouseGroups.end() || group->boxIds.isEmpty())
        return;
    const int targetBoxIndex = boxes.indexOf(group->boxIds.first());
    if (targetBoxIndex < 0)
        return;

    const bool wasCompleted = group->completed;
    const int previousIndex = currentBoxIndex;
    const auto previousSeals = sealedBoxes;
    const auto previousReopened = reopenedBoxes;
    if (wasCompleted) {
        group->completed = false;
        for (const QString &box : std::as_const(group->boxIds)) {
            if (sealedBoxes.contains(box))
                reopenedBoxes.insert(box, sealedBoxes.take(box));
        }
    }
    currentBoxIndex = targetBoxIndex;
    if (!saveSessionState()) {
        group->completed = wasCompleted;
        sealedBoxes = previousSeals;
        reopenedBoxes = previousReopened;
        currentBoxIndex = previousIndex;
        QMessageBox::warning(this, QStringLiteral("保存失败"),
            QStringLiteral("无法保存分仓组状态。请检查保存目录后重试。"));
        return;
    }

    expandedWarehouseGroups.insert(number);
    collapsedWarehouseGroups.remove(number);
    ui->textEdit_wh_scan->clear();
    ui->label_wh_current->setText(wasCompleted
        ? QStringLiteral("第 %1 组已开箱\n可调整商品，再校验五箱并封箱").arg(number)
        : QStringLiteral("第 %1 组 · 继续装箱").arg(number));
    rebuildHistory();
    updateModeUi();
    focusPackingInput();
}

bool MainWindow::enterWarehouseSealInfo(WarehouseGroup &group)
{
    if (group.boxIds.size() != 5 || !warehouseMismatchText(group).isEmpty())
        return false;

    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("warehouseSealDialog"));
    dialog.setWindowTitle(QStringLiteral("第 %1 组 · 五箱称重封箱").arg(group.number));
    dialog.resize(780, 640);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(12);
    auto *title = new QLabel(QStringLiteral("第 %1 组 · 五箱校验已通过").arg(group.number), &dialog);
    title->setObjectName(QStringLiteral("warehouseSealTitle"));
    layout->addWidget(title);
    auto *hint = new QLabel(QStringLiteral("请填写5箱的重量和箱规。第1箱会自动带入其余4箱；单独调整过的箱子会保留调整值。"), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto *scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *body = new QWidget(scroll);
    auto *grid = new QGridLayout(body);
    grid->setContentsMargins(12, 12, 12, 12);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(12);
    const QStringList headings = {QStringLiteral("箱位"), QStringLiteral("箱号"),
        QStringLiteral("箱重（kg）"), QStringLiteral("箱规（cm）")};
    for (int column = 0; column < headings.size(); ++column) {
        auto *heading = new QLabel(headings.at(column), body);
        heading->setObjectName(QStringLiteral("warehouseSealColumnTitle"));
        grid->addWidget(heading, 0, column);
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 2);
    grid->setColumnStretch(3, 2);
    QVector<QDoubleSpinBox *> weights;
    QVector<QComboBox *> sizes;
    QVector<bool> customWeights(5, false), customSizes(5, false);
    for (int slot = 0; slot < 5; ++slot) {
        const QString box = group.boxIds.at(slot);
        auto *position = new QLabel(QStringLiteral("%1号位").arg(slot + 1), body);
        grid->addWidget(position, slot + 1, 0);
        auto *boxLabel = new QLabel(box, body);
        boxLabel->setTextFormat(Qt::PlainText);
        boxLabel->setWordWrap(true);
        boxLabel->setMinimumWidth(0);
        boxLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        grid->addWidget(boxLabel, slot + 1, 1);
        auto *weight = new QDoubleSpinBox(body);
        weight->setObjectName(QStringLiteral("warehouseSealWeight%1").arg(slot + 1));
        weight->setRange(0, 100000);
        weight->setDecimals(3);
        weight->setSuffix(QStringLiteral(" kg"));
        weight->setSpecialValueText(QStringLiteral("输入箱重"));
        weight->setButtonSymbols(QAbstractSpinBox::NoButtons);
        weight->setKeyboardTracking(slot == 0);
        new SelectWeightOnEntryFilter(weight);
        grid->addWidget(weight, slot + 1, 2);
        weights.append(weight);
        auto *size = new QComboBox(body);
        size->setObjectName(QStringLiteral("warehouseSealSize%1").arg(slot + 1));
        size->addItems({QStringLiteral("40x40x60"), QStringLiteral("30x40x60")});
        size->setPlaceholderText(QStringLiteral("请选择箱规"));
        size->setCurrentIndex(-1);
        grid->addWidget(size, slot + 1, 3);
        sizes.append(size);
        if (reopenedBoxes.contains(box) || sealedBoxes.contains(box)) {
            const BoxSealInfo info = reopenedBoxes.value(box, sealedBoxes.value(box));
            weight->setValue(info.weightKg);
            size->setCurrentIndex(size->findText(info.dimensions));
            customWeights[slot] = customSizes[slot] = true;
        }
    }
    scroll->setWidget(body);
    layout->addWidget(scroll, 1);
    auto *copyFirst = new QPushButton(QStringLiteral("将第1箱重量和箱规应用到其余4箱"), &dialog);
    copyFirst->setObjectName(QStringLiteral("warehouseSealCopyFirst"));
    copyFirst->setAutoDefault(false);
    layout->addWidget(copyFirst, 0, Qt::AlignLeft);
    for (int slot = 1; slot < 5; ++slot) {
        connect(weights.at(slot), &QDoubleSpinBox::valueChanged, &dialog,
                [&, slot] { customWeights[slot] = true; });
        connect(sizes.at(slot), &QComboBox::currentIndexChanged, &dialog,
                [&, slot] { customSizes[slot] = true; });
    }
    connect(weights.first(), &QDoubleSpinBox::valueChanged, &dialog, [&](double value) {
        for (int slot = 1; slot < 5; ++slot) {
            if (!customWeights.at(slot)) {
                QSignalBlocker blocker(weights.at(slot));
                weights.at(slot)->setValue(value);
            }
        }
    });
    connect(sizes.first(), &QComboBox::currentIndexChanged, &dialog, [&](int index) {
        for (int slot = 1; slot < 5; ++slot) {
            if (!customSizes.at(slot)) {
                QSignalBlocker blocker(sizes.at(slot));
                sizes.at(slot)->setCurrentIndex(index);
            }
        }
    });
    connect(copyFirst, &QPushButton::clicked, &dialog, [&] {
        weights.first()->interpretText();
        for (int slot = 1; slot < 5; ++slot) {
            QSignalBlocker weightBlocker(weights.at(slot)), sizeBlocker(sizes.at(slot));
            weights.at(slot)->setValue(weights.first()->value());
            sizes.at(slot)->setCurrentIndex(sizes.first()->currentIndex());
            customWeights[slot] = customSizes[slot] = false;
        }
    });

    auto *error = new QLabel(&dialog);
    error->setObjectName(QStringLiteral("warehouseSealError"));
    error->setWordWrap(true);
    error->setMinimumHeight(24);
    layout->addWidget(error);
    for (int slot = 0; slot < 5; ++slot) {
        connect(weights.at(slot), &QDoubleSpinBox::valueChanged, error, &QLabel::clear);
        connect(sizes.at(slot), &QComboBox::currentIndexChanged, error, &QLabel::clear);
    }
    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    auto *cancel = new QPushButton(QStringLiteral("返回调整"), &dialog);
    cancel->setObjectName(QStringLiteral("warehouseSealCancel"));
    cancel->setAutoDefault(false);
    buttons->addWidget(cancel);
    auto *confirm = new QPushButton(QStringLiteral("保存并封箱（5箱）"), &dialog);
    confirm->setObjectName(QStringLiteral("warehouseSealConfirm"));
    confirm->setAutoDefault(false);
    buttons->addWidget(confirm);
    layout->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(confirm, &QPushButton::clicked, &dialog, [&] {
        QHash<QString, BoxSealInfo> groupSeals;
        const QDateTime sealedAt = QDateTime::currentDateTime();
        for (int slot = 0; slot < 5; ++slot) {
            QDoubleSpinBox *weight = weights.at(slot);
            if (!weight->hasAcceptableInput()) {
                error->setText(QStringLiteral("请填写第 %1 箱的有效重量。").arg(slot + 1));
                weight->setFocus();
                return;
            }
            weight->interpretText();
            if (!std::isfinite(weight->value()) || weight->value() <= 0 || weight->value() > 100000) {
                error->setText(QStringLiteral("第 %1 箱重量必须大于0 kg。").arg(slot + 1));
                weight->setFocus();
                return;
            }
            if (sizes.at(slot)->currentIndex() < 0) {
                error->setText(QStringLiteral("请选择第 %1 箱的箱规。").arg(slot + 1));
                sizes.at(slot)->setFocus();
                return;
            }
            groupSeals.insert(group.boxIds.at(slot), {weight->value(), sizes.at(slot)->currentText(), sealedAt});
        }
        const bool previousCompleted = group.completed;
        const int previousBoxIndex = currentBoxIndex;
        const auto previousSeals = sealedBoxes;
        const auto previousReopened = reopenedBoxes;
        group.completed = true;
        for (auto it = groupSeals.cbegin(); it != groupSeals.cend(); ++it) {
            sealedBoxes.insert(it.key(), it.value());
            reopenedBoxes.remove(it.key());
        }
        if (!previousCompleted) {
            if (const WarehouseGroup *remaining = std::as_const(*this).openWarehouseGroup()) {
                const int nextIndex = boxes.indexOf(remaining->boxIds.value(0));
                if (nextIndex >= 0)
                    currentBoxIndex = nextIndex;
            }
        }
        if (!saveSessionState()) {
            group.completed = previousCompleted;
            currentBoxIndex = previousBoxIndex;
            sealedBoxes = previousSeals;
            reopenedBoxes = previousReopened;
            error->setText(QStringLiteral("保存失败，本组尚未封箱。请检查保存目录后重试，或返回调整。"));
            return;
        }
        dialog.accept();
    });
    dialog.setStyleSheet(QStringLiteral(
        "QDialog#warehouseSealDialog { background:#f3f6fb; }"
        "QDialog#warehouseSealDialog QLabel { font-size:15px; color:#52647c; }"
        "QDialog#warehouseSealDialog QLabel#warehouseSealTitle { color:#047857; font-size:22px; font-weight:700; }"
        "QDialog#warehouseSealDialog QLabel#warehouseSealColumnTitle { color:#334155; font-size:16px; font-weight:700; }"
        "QDialog#warehouseSealDialog QDoubleSpinBox, QDialog#warehouseSealDialog QComboBox { font-size:18px; min-height:28px; }"
        "QDialog#warehouseSealDialog QLabel#warehouseSealError { color:#b42318; }"
        "QPushButton#warehouseSealConfirm { background:#059669; border-color:#059669; color:white; }"));
    return dialog.exec() == QDialog::Accepted;
}

void MainWindow::focusPackingInput()
{
    const WarehouseGroup *group = openWarehouseGroup();
    if (packingMode == PackingMode::Warehouse && (!group || group->boxIds.size() != 5))
        ui->pushButton_wh_create->setFocus();
    else if (boxes.isEmpty())
        activeBoxInput()->setFocus();
    else if (packingMode == PackingMode::Loose && currentBoxIndex >= 0
             && sealedBoxes.contains(boxes.value(currentBoxIndex)))
        ui->pushButton_4->setFocus();
    else
        activeScanInput()->setFocus();
}

void MainWindow::createWarehouseGroup()
{
    WarehouseGroup *pending = openWarehouseGroup();
    if (pending && pending->boxIds.size() >= 5) {
        ui->textEdit_wh_scan->setFocus();
        return;
    }
    QString planError;
    if (!validateWarehousePlan(packingPlan, &planError)) {
        QMessageBox::warning(this, QStringLiteral("分仓计划不符合规则"), planError);
        return;
    }

    // Partial groups from previous versions keep their original slot mapping.
    const QStringList existing = pending ? pending->boxIds : QStringList();
    int number = pending ? pending->number : 1;
    if (!pending) {
        for (const WarehouseGroup &group : std::as_const(warehouseGroups))
            number = qMax(number, group.number + 1);
    }
    QStringList defaults = existing;
    qlonglong next = 1;
    for (const QString &box : std::as_const(boxes)) {
        bool ok = false;
        const qlonglong value = box.toLongLong(&ok);
        if (ok && value >= next && value < std::numeric_limits<qlonglong>::max() - 5)
            next = value + 1;
    }
    while (defaults.size() < 5) {
        const QString candidate = QString::number(next++);
        if (!boxes.contains(candidate) && !defaults.contains(candidate))
            defaults.append(candidate);
    }

    WarehouseGroupDialog dialog(this);
    dialog.setObjectName(QStringLiteral("createWarehouseGroupDialog"));
    dialog.setWindowTitle(QStringLiteral("创建第 %1 组 · 固定5箱").arg(number));
    dialog.setMinimumWidth(460);
    auto *layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 20, 24, 20);
    layout->setSpacing(14);
    auto *intro = new QLabel(QStringLiteral(
        "一次创建完整的一组，1—5号位固定对应下面的箱号。\n"
        "已预填连续箱号，也可逐个扫描或修改；确认后开始装箱。"), &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *bulk = new QLineEdit(&dialog);
    bulk->setObjectName(QStringLiteral("groupBoxBulkInput"));
    bulk->setPlaceholderText(QStringLiteral("可粘贴5个箱号，用空格或逗号分隔"));
    layout->addWidget(bulk);
    auto *grid = new QGridLayout;
    QVector<QLineEdit *> inputs;
    for (int slot = 0; slot < 5; ++slot) {
        grid->addWidget(new QLabel(QStringLiteral("%1号箱位").arg(slot + 1), &dialog), slot, 0);
        auto *input = new QLineEdit(defaults.at(slot), &dialog);
        input->setObjectName(QStringLiteral("groupBoxInput%1").arg(slot + 1));
        input->setReadOnly(slot < existing.size());
        grid->addWidget(input, slot, 1);
        inputs.append(input);
    }
    layout->addLayout(grid);
    auto *error = new QLabel(&dialog);
    error->setObjectName(QStringLiteral("groupCreateError"));
    error->setStyleSheet(QStringLiteral("color:#b42318; font-size:13px;"));
    error->setWordWrap(true);
    layout->addWidget(error);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("创建整组（5箱）"));
    buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("confirmCreateGroupButton"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(bulk, &QLineEdit::textChanged, &dialog, [inputs, existing, error](const QString &text) {
        const QStringList values = text.split(
            QRegularExpression(QStringLiteral("[\\s,，;；、]+")), Qt::SkipEmptyParts);
        if (values.size() != 5) {
            error->setText(text.isEmpty() ? QString() : QStringLiteral("批量填写需要恰好5个箱号。"));
            return;
        }
        for (int slot = 0; slot < existing.size(); ++slot) {
            if (values.at(slot) != existing.at(slot)) {
                error->setText(QStringLiteral("旧组已有箱号不能变更，请保持前面的箱位对应关系。"));
                return;
            }
        }
        for (int slot = 0; slot < 5; ++slot)
            inputs.at(slot)->setText(values.at(slot));
        error->clear();
    });
    QStringList confirmedBoxes;
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        // A malformed bulk entry must not silently fall back to the defaults.
        if (!bulk->text().trimmed().isEmpty()) {
            const QStringList values = bulk->text().split(
                QRegularExpression(QStringLiteral("[\\s,，;；、]+")), Qt::SkipEmptyParts);
            if (values.size() != 5) {
                error->setText(QStringLiteral("批量填写需要恰好5个箱号，或清空批量输入后逐项填写。"));
                return;
            }
            for (int slot = 0; slot < 5; ++slot) {
                if (values.at(slot) != inputs.at(slot)->text().trimmed()) {
                    error->setText(QStringLiteral("批量输入与箱位内容不同，请清空批量输入后确认箱位。"));
                    return;
                }
            }
        }
        QStringList candidate;
        for (int slot = 0; slot < 5; ++slot) {
            const QString box = inputs.at(slot)->text().trimmed();
            if (box.isEmpty() || box.contains(QRegularExpression(QStringLiteral("[\\s,，;；、]")))) {
                error->setText(QStringLiteral("请填写%1号位的单个有效箱号。").arg(slot + 1));
                inputs.at(slot)->setFocus();
                return;
            }
            if (candidate.contains(box) || (boxes.contains(box) && !existing.contains(box))) {
                error->setText(QStringLiteral("箱号 %1 重复或已被其他组使用。").arg(box));
                inputs.at(slot)->setFocus();
                return;
            }
            candidate.append(box);
        }
        confirmedBoxes = candidate;
        dialog.accept();
    });
    for (int slot = 0; slot < 5; ++slot) {
        connect(inputs.at(slot), &QLineEdit::returnPressed, &dialog, [&, slot] {
            if (slot < 4) {
                inputs.at(slot + 1)->setFocus();
                inputs.at(slot + 1)->selectAll();
            } else {
                buttons->button(QDialogButtonBox::Ok)->click();
            }
        });
    }
    buttons->button(QDialogButtonBox::Ok)->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Ok)->setDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setDefault(false);
    inputs.at(qMin(existing.size(), 4))->setFocus();
    inputs.at(qMin(existing.size(), 4))->selectAll();
    if (dialog.exec() != QDialog::Accepted)
        return;

    // Commit all five boxes together only after every validation passes.
    if (!pending) {
        warehouseGroups.append({number, confirmedBoxes, false});
    } else {
        pending->boxIds = confirmedBoxes;
        pending->completed = false;
    }
    for (const QString &box : confirmedBoxes) {
        if (!boxes.contains(box))
            boxes.append(box);
    }
    currentBoxIndex = boxes.indexOf(confirmedBoxes.first());
    expandedWarehouseGroups.insert(number);
    collapsedWarehouseGroups.remove(number);
    ui->label_wh_current->setText(QStringLiteral(
        "<div align='center'><span style='font-size:32px;font-weight:900;'>第 %1 组已就绪</span>"
        "<br><span style='font-size:22px;'>5个箱子 · 请开始扫描商品</span></div>").arg(number));
    rebuildHistory();
    updateModeUi();
    saveSessionState();
    ui->textEdit_wh_scan->setFocus();
    ui->scrollArea_wh_history->verticalScrollBar()->setValue(0);
}

bool MainWindow::isBoxLocked(const QString &box) const
{
    return sealedBoxes.contains(box) || isWarehouseBoxLocked(box);
}

QString MainWindow::nextBoxNumber(const QString &box) const
{
    const auto match = QRegularExpression(QStringLiteral("^(.*?)([0-9]+)$")).match(box);
    const QString prefix = match.hasMatch() ? match.captured(1) : box + QLatin1Char('-');
    QString digits = match.hasMatch() ? match.captured(2) : QStringLiteral("0");
    // Increment decimal text directly, preserving zero padding and avoiding integer overflow.
    for (;;) {
        int index = digits.size() - 1;
        while (index >= 0 && digits.at(index) == QLatin1Char('9')) {
            digits[index--] = QLatin1Char('0');
        }
        if (index < 0)
            digits.prepend(QLatin1Char('1'));
        else
            digits[index] = QChar(digits.at(index).unicode() + 1);
        const QString candidate = prefix + digits;
        if (!boxes.contains(candidate))
            return candidate;
    }
}

void MainWindow::updateSealUi()
{
    const bool valid = currentBoxIndex >= 0 && currentBoxIndex < boxes.size();
    const QString box = valid ? boxes.at(currentBoxIndex) : QString();
    const bool sealed = sealedBoxes.contains(box);
    const bool reopened = reopenedBoxes.contains(box);
    if (sealEditingBox != box) {
        sealEditingBox = box;
        const BoxSealInfo info = sealed ? sealedBoxes.value(box) : reopenedBoxes.value(box);
        ui->sealWeightInput->setValue(info.weightKg);
        ui->sealSizeCombo->setCurrentIndex(ui->sealSizeCombo->findText(info.dimensions));
        ui->sealBoxMessage->setStyleSheet(QString());
        ui->sealBoxMessage->setText(reopened
            ? QStringLiteral("已带入原重量和箱规，请核对后重新封箱。")
            : QStringLiteral("封箱后锁定本箱商品，自动切换到下一箱。"));
    }
    ui->sealWeightInput->setEnabled(valid && !sealed);
    ui->sealSizeCombo->setEnabled(valid && !sealed);
    ui->sealBoxButton->setEnabled(valid && !sealed);
    ui->textEdit->setEnabled(valid && !sealed);
    ui->sealBoxButton->setText(sealed ? QStringLiteral("本箱已封箱")
        : (reopened ? QStringLiteral("重新封箱") : QStringLiteral("封箱并创建下一箱")));
    if (!valid) {
        ui->sealBoxStatus->setText(QStringLiteral("请先在右侧创建箱号。"));
        ui->sealBoxMessage->setStyleSheet(QString());
        ui->sealBoxMessage->setText(QStringLiteral("封箱后锁定本箱商品，自动切换到下一箱。"));
    } else if (sealed) {
        const BoxSealInfo info = sealedBoxes.value(box);
        ui->sealBoxStatus->setText(QStringLiteral("箱号 %1 · 已封箱\n%2 kg · %3 cm")
            .arg(box, QString::number(info.weightKg, 'f', 3), info.dimensions));
        ui->sealBoxMessage->setStyleSheet(QString());
        ui->sealBoxMessage->setText(QStringLiteral("在左侧装箱明细中点击箱号旁的“开箱调整”。"));
    } else {
        int total = 0;
        for (int count : countsForBox(box)) total += count;
        ui->sealBoxStatus->setText(reopened
            ? QStringLiteral("箱号 %1 · 已开箱 · 已装 %2 件").arg(box).arg(total)
            : QStringLiteral("箱号 %1 · 已装 %2 件\n封箱后下一箱：%3")
                .arg(box).arg(total).arg(nextBoxNumber(box)));
    }
}

void MainWindow::reopenBox(const QString &box)
{
    const int targetIndex = boxes.indexOf(box);
    if (packingMode != PackingMode::Loose || targetIndex < 0 || !sealedBoxes.contains(box))
        return;

    const int previousIndex = currentBoxIndex;
    reopenedBoxes.insert(box, sealedBoxes.take(box));
    currentBoxIndex = targetIndex;
    if (!saveSessionState()) {
        sealedBoxes.insert(box, reopenedBoxes.take(box));
        currentBoxIndex = previousIndex;
        ui->sealBoxMessage->setStyleSheet(QStringLiteral("color:#b42318; font-size:12px;"));
        ui->sealBoxMessage->setText(QStringLiteral("箱号 %1 开箱保存失败，请检查保存目录后重试。").arg(box));
        return;
    }

    sealEditingBox.clear();
    ui->textEdit_2->setPlainText(box);
    ui->textEdit_2->setAlignment(Qt::AlignCenter);
    ui->textEdit->clear();
    ui->label_6->clear();
    rebuildHistory();
    updateModeUi();
    focusPackingInput();
}

void MainWindow::sealCurrentBox()
{
    if (packingMode != PackingMode::Loose)
        return;
    const auto error = [this](const QString &message) {
        ui->sealBoxMessage->setStyleSheet(QStringLiteral("color:#b42318; font-size:12px;"));
        ui->sealBoxMessage->setText(message);
    };
    if (currentBoxIndex < 0 || currentBoxIndex >= boxes.size()) {
        error(QStringLiteral("请先创建箱号。"));
        return;
    }
    const QString box = boxes.at(currentBoxIndex);
    if (isBoxLocked(box)) {
        error(QStringLiteral("本箱已锁定，不能重复封箱。"));
        return;
    }
    if (countsForBox(box).isEmpty()) {
        error(QStringLiteral("空箱不能封箱，请先扫描商品。"));
        return;
    }
    if (!ui->sealWeightInput->hasAcceptableInput()) {
        error(QStringLiteral("请输入有效的箱子重量。"));
        return;
    }
    ui->sealWeightInput->interpretText();
    const double weight = ui->sealWeightInput->value();
    if (!std::isfinite(weight) || weight <= 0) {
        error(QStringLiteral("请输入大于 0 的重量，单位为 kg。"));
        ui->sealWeightInput->setFocus();
        return;
    }
    if (ui->sealSizeCombo->currentIndex() < 0) {
        error(QStringLiteral("请选择箱规：40x40x60 或 30x40x60 cm。"));
        ui->sealSizeCombo->setFocus();
        return;
    }
    const bool resealing = reopenedBoxes.contains(box);
    const BoxSealInfo previousSeal = reopenedBoxes.take(box);
    const QString nextBox = resealing ? box : nextBoxNumber(box);
    const int previousIndex = currentBoxIndex;
    sealedBoxes.insert(box, {weight, ui->sealSizeCombo->currentText(), QDateTime::currentDateTime()});
    if (!resealing) {
        boxes.append(nextBox);
        currentBoxIndex = boxes.size() - 1;
    }
    if (!saveSessionState()) {
        sealedBoxes.remove(box);
        if (resealing) {
            reopenedBoxes.insert(box, previousSeal);
        } else {
            boxes.removeLast();
            currentBoxIndex = previousIndex;
        }
        error(QStringLiteral("封箱数据保存失败，请检查磁盘空间与权限后重试。本箱尚未封箱。"));
        return;
    }
    ui->textEdit_2->setPlainText(nextBox);
    ui->textEdit_2->setAlignment(Qt::AlignCenter);
    ui->label_6->clear();
    ui->textEdit->clear();
    rebuildHistory();
    updateModeUi();
    ui->sealBoxMessage->setStyleSheet(QStringLiteral("color:#16833a; font-size:12px;"));
    ui->sealBoxMessage->setText(resealing
        ? QStringLiteral("箱号 %1 已重新封箱，重量和箱规已保存。").arg(box)
        : QStringLiteral("箱号 %1 已封箱，已创建并切换到 %2。").arg(box, nextBox));
    focusPackingInput();
}

void MainWindow::createBox()
{
    if (packingMode == PackingMode::Warehouse) {
        createWarehouseGroup();
        return;
    }
    QLineEdit *boxInput = activeBoxInput();
    QTextEdit *boxDisplay = activeBoxDisplay();
    const QString boxText = boxInput->text().trimmed();
    if (boxText.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请输入箱号。"));
        return;
    }

    const QString box = boxText;
    int index = boxes.indexOf(box);
    if (index < 0) {
        boxes.append(box);
        index = boxes.size() - 1;
    }
    currentBoxIndex = index;
    boxDisplay->setPlainText(box);
    boxDisplay->setAlignment(Qt::AlignCenter);
    boxInput->clear();
    updateModeUi();
    saveSessionState();
    focusPackingInput();
}

void MainWindow::switchBox(int offset)
{
    if (boxes.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("请先创建箱号。"));
        return;
    }
    if (packingMode == PackingMode::Warehouse && currentBoxIndex >= 0) {
        WarehouseGroup *group = warehouseGroupForBox(boxes.at(currentBoxIndex));
        if (group) {
            const int slot = group->boxIds.indexOf(boxes.at(currentBoxIndex));
            const int nextSlot = qBound(0, slot + offset, group->boxIds.size() - 1);
            currentBoxIndex = boxes.indexOf(group->boxIds.at(nextSlot));
        }
    } else {
        currentBoxIndex = qBound(0, currentBoxIndex + offset, boxes.size() - 1);
    }
    if (packingMode == PackingMode::Warehouse) {
        updateModeUi();
    } else {
        activeBoxDisplay()->setPlainText(boxes.at(currentBoxIndex));
        activeBoxDisplay()->setAlignment(Qt::AlignCenter);
    }
    updateModeUi();
    saveSessionState();
    focusPackingInput();
}

void MainWindow::processScanInput()
{
    QTextEdit *scanInput = activeScanInput();
    QLabel *currentScanLabel = activeCurrentScanLabel();
    QString code = scanInput->toPlainText().trimmed();
    code.remove('\r');
    code.remove('\n');
    if (code.size() < 10)
        return;
    scanInput->blockSignals(true);
    scanInput->clear();
    scanInput->blockSignals(false);
    if (code.size() != 10) {
        QMessageBox::warning(this, QStringLiteral("扫码错误"), QStringLiteral("FNSKU必须为10个字符。"));
        return;
    }

    if (currentBoxIndex < 0 || currentBoxIndex >= boxes.size()) {
        QMessageBox::warning(this, QStringLiteral("无法入库"), packingMode == PackingMode::Warehouse
            ? QStringLiteral("请先准备本组的5个箱号，再进行扫码入库。")
            : QStringLiteral("请先创建箱号，再进行扫码入库。"));
        return;
    }

    QString targetBox = boxes.at(currentBoxIndex);
    WarehouseGroup *warehouseGroup = nullptr;
    int warehouseSlot = 0;
    if (packingMode == PackingMode::Warehouse) {
        warehouseGroup = openWarehouseGroup();
        if (!warehouseGroup) {
            QMessageBox::warning(this, QStringLiteral("请创建下一组"),
                QStringLiteral("当前没有正在装箱的分仓组，请先准备下一组5个箱号。"));
            return;
        }
        if (warehouseGroup->boxIds.size() != 5) {
            QMessageBox::warning(this, QStringLiteral("箱号未准备齐"),
                QStringLiteral("第 %1 组目前只准备了 %2/5 个箱号，请先准备齐5箱。")
                    .arg(warehouseGroup->number).arg(warehouseGroup->boxIds.size()));
            focusPackingInput();
            return;
        }

        const QString key = code.trimmed().toUpper();
        int targetSlot = 0;
        int minimumCount = countsForBox(warehouseGroup->boxIds.first()).value(key);
        for (int slot = 1; slot < 5; ++slot) {
            const int count = countsForBox(warehouseGroup->boxIds.at(slot)).value(key);
            if (count < minimumCount) {
                minimumCount = count;
                targetSlot = slot;
            }
        }
        warehouseSlot = targetSlot + 1;
        targetBox = warehouseGroup->boxIds.at(targetSlot);
        currentBoxIndex = boxes.indexOf(targetBox);
    }
    if (isBoxLocked(targetBox)) {
        QMessageBox::warning(this, QStringLiteral("箱子已锁定"),
            QStringLiteral("箱号 %1 已封箱或完成校验，不能继续扫码，请切换到未封箱的箱子。").arg(targetBox));
        return;
    }
    const ProductIndexRecord product = productIndex.value(code);
    const QString displaySku = !product.msku.trimmed().isEmpty()
        ? product.msku.trimmed() : product.sku.trimmed();
    ScanRecord record{code, displaySku, product.title, targetBox,
                      QDateTime::currentDateTime()};
    record.packingMode = static_cast<int>(packingMode);
    if (warehouseGroup) {
        record.warehouseGroup = warehouseGroup->number;
        record.warehouseSlot = warehouseSlot;
    }
    addRecord(record);
    playPackedAnnouncement();
    if (warehouseGroup) {
        const QString shownSku = displaySku.isEmpty() ? QStringLiteral("未找到SKU") : displaySku;
        currentScanLabel->setText(QStringLiteral(
            "<div align='center'><span style='font-size:46px;font-weight:900;'>放入 %1 号位</span>"
            "<br><span style='font-size:26px;'>箱号：%2</span>"
            "<br><span style='font-size:18px;'>%3　SKU：%4</span></div>")
            .arg(warehouseSlot)
            .arg(targetBox.toHtmlEscaped(), code.toHtmlEscaped(), shownSku.toHtmlEscaped()));
        currentScanLabel->setToolTip(product.title);
    } else if (displaySku.isEmpty()) {
        currentScanLabel->setText(code + QStringLiteral("\n未找到SKU"));
    } else {
        currentScanLabel->setText(QStringLiteral("%1\nSKU: %2").arg(code, displaySku));
        currentScanLabel->setToolTip(product.title);
    }
}

void MainWindow::addRecord(const ScanRecord &record)
{
    records.append(record);
    rebuildHistory();
    rebuildPackingPlan();
    updateModeUi();
    saveSessionState();
    QScrollArea *targetScrollArea = activeHistoryScrollArea();
    QTimer::singleShot(0, this, [targetScrollArea] {
        if (targetScrollArea)
            targetScrollArea->verticalScrollBar()->setValue(0);
    });
}

void MainWindow::rebuildHistory()
{
    QVBoxLayout *targetLayout = activeHistoryLayout();
    QWidget *targetContents = activeHistoryContents();
    if (!targetLayout || !targetContents)
        return;
    while (targetLayout->count() > 1) {
        QLayoutItem *item = targetLayout->takeAt(0);
        if (item->widget())
            delete item->widget();
        delete item;
    }
    QStringList boxOrder;
    QHash<QString, QVBoxLayout *> boxTargets;
    if (packingMode == PackingMode::Warehouse) {
        if (warehouseGroups.isEmpty()) {
            auto *empty = new QLabel(QStringLiteral("还没有装箱组\n\n点击右侧“创建一组”，一次创建5箱。"), targetContents);
            empty->setWordWrap(true);
            empty->setAlignment(Qt::AlignCenter);
            empty->setStyleSheet(QStringLiteral("color:#718096; padding:28px 12px;"));
            targetLayout->insertWidget(0, empty);
        }
        const WarehouseGroup *activeGroup = openWarehouseGroup();
        for (int index = warehouseGroups.size() - 1; index >= 0; --index) {
            const WarehouseGroup &group = warehouseGroups.at(index);
            auto *card = new QWidget(targetContents);
            card->setObjectName(QStringLiteral("warehouseGroupCard"));
            card->setProperty("groupNumber", group.number);
            auto *layout = new QVBoxLayout(card);
            layout->setSizeConstraint(QLayout::SetMinimumSize);
            layout->setContentsMargins(12, 12, 12, 12);
            layout->setSpacing(8);
            int total = 0;
            const bool complete = warehouseGroupComplete(group);
            const QString state = complete
                ? (warehouseGroupSealed(group) ? QStringLiteral("已封箱 · 已锁定") : QStringLiteral("已校验 · 待补录箱重"))
                : (group.boxIds.size() < 5 ? QStringLiteral("待补齐箱号") : QStringLiteral("装箱中"));
            auto *heading = new QLabel(QStringLiteral("第 %1 组  ·  %2").arg(group.number).arg(state), card);
            heading->setObjectName(QStringLiteral("warehouseGroupHeading"));
            heading->setWordWrap(true);
            layout->addWidget(heading);
            auto *summary = new QGridLayout;
            summary->setHorizontalSpacing(10);
            summary->setVerticalSpacing(4);
            for (int slot = 0; slot < 5; ++slot) {
                const QString box = group.boxIds.value(slot);
                int quantity = 0;
                for (int count : countsForBox(box)) quantity += count;
                total += quantity;
                auto *position = new QLabel(QStringLiteral("%1号位").arg(slot + 1), card);
                position->setObjectName(QStringLiteral("warehouseGroupPosition"));
                auto *boxLabel = new QLabel(box.isEmpty() ? QStringLiteral("待填写") : box, card);
                boxLabel->setObjectName(QStringLiteral("warehouseGroupBoxNumber"));
                boxLabel->setTextFormat(Qt::PlainText);
                boxLabel->setWordWrap(true);
                boxLabel->setMinimumWidth(0);
                auto *countLabel = new QLabel(QStringLiteral("%1 件").arg(quantity), card);
                countLabel->setObjectName(QStringLiteral("warehouseGroupQuantity"));
                countLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                summary->addWidget(position, slot, 0);
                summary->addWidget(boxLabel, slot, 1);
                summary->addWidget(countLabel, slot, 2);
            }
            summary->setColumnStretch(1, 1);
            layout->addLayout(summary);
            auto *totals = new QLabel(QStringLiteral("%1 / 5 箱  ·  合计 %2 件")
                .arg(group.boxIds.size()).arg(total), card);
            totals->setObjectName(QStringLiteral("warehouseGroupTotals"));
            layout->addWidget(totals);
            if (complete && !warehouseGroupSealed(group)) {
                auto *fillSeals = new QPushButton(QStringLiteral("补录5箱重量与箱规"), card);
                fillSeals->setObjectName(QStringLiteral("warehouseGroupSealButton"));
                layout->addWidget(fillSeals);
                connect(fillSeals, &QPushButton::clicked, this, [this, number = group.number] {
                    for (WarehouseGroup &existing : warehouseGroups) {
                        if (existing.number != number)
                            continue;
                        if (enterWarehouseSealInfo(existing)) {
                            rebuildHistory();
                            updateModeUi();
                        }
                        return;
                    }
                });
            }
            if (complete || (!group.completed && !group.boxIds.isEmpty() && &group != activeGroup)) {
                auto *activate = new QPushButton(complete ? QStringLiteral("整组开箱调整")
                                                          : QStringLiteral("继续装箱"), card);
                activate->setObjectName(complete ? QStringLiteral("reopenWarehouseGroupButton")
                                                 : QStringLiteral("activateWarehouseGroupButton"));
                layout->addWidget(activate);
                connect(activate, &QPushButton::clicked, this,
                        [this, number = group.number] { activateWarehouseGroup(number); });
            }
            auto *toggle = new QPushButton(card);
            toggle->setObjectName(QStringLiteral("toggleGroupDetails"));
            toggle->setCheckable(true);
            const bool expanded = expandedWarehouseGroups.contains(group.number)
                || (!complete && !collapsedWarehouseGroups.contains(group.number));
            toggle->setChecked(expanded);
            toggle->setText(expanded ? QStringLiteral("收起五箱商品明细") : QStringLiteral("展开五箱商品明细"));
            layout->addWidget(toggle);
            auto *body = new QWidget(card);
            body->setObjectName(QStringLiteral("warehouseGroupDetails"));
            auto *bodyLayout = new QVBoxLayout(body);
            bodyLayout->setSizeConstraint(QLayout::SetMinimumSize);
            bodyLayout->setContentsMargins(0, 0, 0, 0);
            bodyLayout->setSpacing(6);
            layout->addWidget(body);
            body->setVisible(expanded);
            connect(toggle, &QPushButton::toggled, this, [this, card, layout, body, toggle, number = group.number](bool checked) {
                body->setVisible(checked);
                toggle->setText(checked ? QStringLiteral("收起五箱商品明细") : QStringLiteral("展开五箱商品明细"));
                if (checked) {
                    expandedWarehouseGroups.insert(number);
                    collapsedWarehouseGroups.remove(number);
                } else {
                    expandedWarehouseGroups.remove(number);
                    collapsedWarehouseGroups.insert(number);
                }
                layout->invalidate();
                layout->activate();
                card->setMinimumHeight(layout->minimumSize().height());
                card->setMaximumHeight(checked ? QWIDGETSIZE_MAX : layout->sizeHint().height());
                warehouseHistoryLayout->invalidate();
                warehouseHistoryLayout->activate();
            });
            card->setStyleSheet(QStringLiteral(
                "QWidget#warehouseGroupCard { background:white; border:1px solid %1; border-radius:10px; }"
                "QLabel#warehouseGroupHeading { color:%2; font-size:18px; font-weight:700; border:none; }"
                "QLabel#warehouseGroupPosition, QLabel#warehouseGroupBoxNumber, QLabel#warehouseGroupQuantity { color:#52647c; font-size:16px; }"
                "QLabel#warehouseGroupTotals { color:#52647c; font-size:16px; padding:4px 0; }"
                "QPushButton#toggleGroupDetails { background:#f2f5fa; color:#64748b; border:none; font-size:12px; min-height:18px; }")
                .arg(complete ? QStringLiteral("#c7e8da") : QStringLiteral("#d3def0"),
                     complete ? QStringLiteral("#16833a") : QStringLiteral("#334155")));
            targetLayout->insertWidget(targetLayout->count() - 1, card);
            // Stable slot order includes empty boxes from the moment a group is created.
            for (const QString &box : group.boxIds) {
                boxOrder.append(box);
                boxTargets.insert(box, bodyLayout);
            }
        }
    } else {
        if (records.isEmpty()) {
            auto *empty = new QLabel(QStringLiteral("等待第一件商品\n\n创建箱号后，扫描商品 FNSKU。\n装箱记录将在这里显示。"), targetContents);
            empty->setWordWrap(true);
            empty->setAlignment(Qt::AlignCenter);
            empty->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:13px; padding:44px 12px;"));
            targetLayout->insertWidget(0, empty);
        }
        for (int i = records.size() - 1; i >= 0; --i) {
            if (!boxOrder.contains(records.at(i).box))
                boxOrder.append(records.at(i).box);
        }
    }

    for (const QString &box : boxOrder) {
        QVector<int> recordIndexes;
        for (int i = records.size() - 1; i >= 0; --i) {
            if (records.at(i).box == box)
                recordIndexes.append(i);
        }

        QVBoxLayout *boxTarget = boxTargets.value(box, targetLayout);
        auto *boxCard = new QWidget(boxTarget->parentWidget());
        boxCard->setObjectName("boxCard");
        auto *boxLayout = new QVBoxLayout(boxCard);
        boxLayout->setSizeConstraint(QLayout::SetMinimumSize);
        boxLayout->setContentsMargins(8, 7, 8, 7);
        boxLayout->setSpacing(5);

        const bool locked = isBoxLocked(box);
        boxCard->setAttribute(Qt::WA_StyledBackground, true);
        boxCard->setProperty("locked", locked);
        boxCard->setProperty("current", currentBoxIndex >= 0 && boxes.value(currentBoxIndex) == box);
        QString boxTitleText = QStringLiteral("箱号 %1").arg(box);
        if (const WarehouseGroup *group = warehouseGroupForBox(box))
            boxTitleText = QStringLiteral("%1号位 · %2").arg(group->boxIds.indexOf(box) + 1).arg(box);
        boxCard->setProperty("boxNumber", box);
        auto *heading = new QHBoxLayout;
        heading->setSpacing(8);
        auto *boxTitle = new QLabel(boxTitleText, boxCard);
        boxTitle->setTextFormat(Qt::PlainText);
        boxTitle->setWordWrap(true);
        boxTitle->setMinimumWidth(0);
        boxTitle->setObjectName(QStringLiteral("boxTitle"));
        heading->addWidget(boxTitle, 1);
        if (packingMode == PackingMode::Loose && sealedBoxes.contains(box)) {
            auto *reopen = new QPushButton(QStringLiteral("开箱调整"), boxCard);
            reopen->setObjectName(QStringLiteral("reopenBoxButton"));
            reopen->setAccessibleName(QStringLiteral("开箱调整：箱号 %1").arg(box));
            heading->addWidget(reopen, 0, Qt::AlignTop);
            connect(reopen, &QPushButton::clicked, this,
                    [this, box] { reopenBox(box); }, Qt::QueuedConnection);
        }
        auto *state = new QLabel(locked
            ? (sealedBoxes.contains(box) ? QStringLiteral("已封箱") : QStringLiteral("已锁定"))
            : QStringLiteral("装箱中"), boxCard);
        state->setObjectName(QStringLiteral("boxStatePill"));
        state->setProperty("locked", locked);
        heading->addWidget(state, 0, Qt::AlignTop);
        boxLayout->addLayout(heading);
        QString metadata = QStringLiteral("已装 %1 件").arg(recordIndexes.size());
        if (sealedBoxes.contains(box)) {
            const BoxSealInfo info = sealedBoxes.value(box);
            metadata += QStringLiteral("\n箱重 %1 kg\n箱规 %2 cm")
                .arg(QString::number(info.weightKg, 'f', 3), info.dimensions);
        }
        auto *details = new QLabel(metadata, boxCard);
        details->setObjectName(QStringLiteral("boxMetadata"));
        details->setWordWrap(true);
        details->setMinimumWidth(0);
        boxLayout->addWidget(details);

        QStringList productOrder;
        QHash<QString, QVector<int>> groupedRecords;
        for (int recordIndex : recordIndexes) {
            const ScanRecord &record = records.at(recordIndex);
            const QString key = record.fnsku.trimmed().toUpper();
            if (!groupedRecords.contains(key))
                productOrder.append(key);
            groupedRecords[key].append(recordIndex);
        }

        if (productOrder.isEmpty()) {
            auto *empty = new QLabel(QStringLiteral("暂无商品 · 等待扫码"), boxCard);
            empty->setStyleSheet(QStringLiteral("color:#94a3b8; font-size:13px; padding:4px;"));
            boxLayout->addWidget(empty);
        }
        for (const QString &key : productOrder) {
            const QVector<int> indexes = groupedRecords.value(key);
            const int newestRecordIndex = indexes.first();
            const ScanRecord &record = records.at(newestRecordIndex);
            const ProductIndexRecord indexedProduct = productIndex.value(record.fnsku.trimmed().toUpper());
            const QString displaySku = !indexedProduct.msku.trimmed().isEmpty()
                ? indexedProduct.msku.trimmed()
                : (!indexedProduct.sku.trimmed().isEmpty() ? indexedProduct.sku.trimmed() : record.sku);
            auto *row = new QWidget(boxCard);
            row->setObjectName(QStringLiteral("scanRow"));
            row->setAttribute(Qt::WA_StyledBackground, true);
            auto *rowLayout = new QVBoxLayout(row);
            rowLayout->setContentsMargins(9, 8, 9, 8);
            rowLayout->setSpacing(5);
            auto *code = new QLabel(record.fnsku, row);
            code->setObjectName(QStringLiteral("scanCode"));
            code->setTextFormat(Qt::PlainText);
            code->setMinimumWidth(0);
            rowLayout->addWidget(code);
            auto *quantity = new QLabel(QStringLiteral("%1 件").arg(indexes.size()), row);
            quantity->setObjectName(QStringLiteral("quantityLabel"));
            auto *sku = new QLabel(QStringLiteral("SKU：%1")
                .arg(displaySku.isEmpty() ? QStringLiteral("未匹配") : displaySku), row);
            sku->setTextFormat(Qt::PlainText);
            sku->setObjectName(QStringLiteral("scanSku"));
            sku->setWordWrap(true);
            sku->setMinimumWidth(0);
            sku->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            sku->setToolTip(displaySku);
            rowLayout->addWidget(sku);
            auto *footer = new QHBoxLayout;
            footer->setSpacing(6);
            footer->addWidget(quantity, 0);
            auto *time = new QLabel(record.scannedAt.toString(QStringLiteral("HH:mm:ss")), row);
            time->setObjectName(QStringLiteral("scanTime"));
            time->setToolTip(record.scannedAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
            footer->addWidget(time, 1, Qt::AlignRight | Qt::AlignVCenter);
            auto *remove = new QPushButton(QStringLiteral("删除一个"), row);
            remove->setObjectName(QStringLiteral("removeButton"));
            remove->setToolTip(QStringLiteral("从本箱移除一件此商品"));
            remove->setEnabled(!locked);
            footer->addWidget(remove);
            rowLayout->addLayout(footer);
            const QString recordBox = record.box;
            connect(remove, &QPushButton::clicked, this, [this, newestRecordIndex, recordBox] {
                if (isBoxLocked(recordBox)) {
                    QMessageBox::warning(this, QStringLiteral("箱子已锁定"),
                        QStringLiteral("已封箱或完成校验的箱子不能删除商品。"));
                    return;
                }
                records.removeAt(newestRecordIndex);
                rebuildHistory();
                rebuildPackingPlan();
                updateModeUi();
                saveSessionState();
            });
            boxLayout->addWidget(row);
        }

        boxCard->setStyleSheet(QStringLiteral(
            "QWidget#boxCard { background:white; border:1px solid #e0e7f0; border-radius:9px; }"
            "QWidget#boxCard[current=\"true\"] { border-color:#9bbcf5; }"
            "QLabel#boxTitle { color:#334155; font-size:22px; font-weight:700; border:none; }"
            "QLabel#boxMetadata { color:#52647c; font-size:16px; padding-bottom:3px; }"
            "QLabel#boxStatePill { color:#2563eb; background:#eff6ff; border:none; border-radius:5px; padding:3px 7px; font-size:12px; }"
            "QLabel#boxStatePill[locked=\"true\"] { color:#047857; background:#ecfdf5; }"
            "QPushButton#reopenBoxButton { background:#eff6ff; color:#1d4ed8; border:1px solid #bfdbfe; border-radius:5px; padding:3px 8px; font-size:13px; min-height:21px; }"
            "QPushButton#reopenBoxButton:hover { background:#dbeafe; border-color:#93c5fd; }"
            "QWidget#scanRow { background:#f7f9fc; border:none; border-radius:6px; }"
            "QLabel#scanCode { color:#263b55; font-size:20px; font-weight:700; }"
            "QLabel#scanSku { color:#52647c; font-size:17px; font-weight:600; }"
            "QLabel#scanTime { color:#a1adbd; font-size:10px; }"
            "QLabel#quantityLabel { color:#1d4ed8; background:#eaf1ff; border-radius:5px; padding:3px 8px; font-size:20px; font-weight:700; }"
            "QPushButton#removeButton { background:#fff1f2; color:#d36777; border:none; border-radius:5px; padding:3px 9px; font-size:11px; min-height:18px; }"
            "QPushButton#removeButton:hover { background:#ffe4e8; color:#be123c; }"
            "QPushButton#removeButton:disabled { background:#e9edf3; color:#b2bcc9; }")
        );
        if (boxTarget == targetLayout)
            targetLayout->insertWidget(targetLayout->count() - 1, boxCard);
        else
            boxTarget->addWidget(boxCard);
    }
}

void MainWindow::clearRecords()
{
    records.clear();
    sealedBoxes.clear();
    reopenedBoxes.clear();
    sealEditingBox.clear();
    ui->sealWeightInput->setValue(0);
    ui->sealSizeCombo->setCurrentIndex(-1);
    expandedWarehouseGroups.clear();
    collapsedWarehouseGroups.clear();
    ui->label_6->clear();
    ui->label_wh_current->clear();
    ui->textEdit->clear();
    ui->textEdit_wh_scan->clear();
    ui->textEdit_2->clear();
    ui->textEdit_wh_box->clear();
    ui->lineEdit->clear();
    ui->lineEdit_wh_box->clear();
    boxes.clear();
    warehouseGroups.clear();
    currentBoxIndex = -1;
    rebuildHistory();
    rebuildPackingPlan();
    updateModeUi();
    saveSessionState();
}

void MainWindow::confirmClearPackingData()
{
    if (records.isEmpty() && boxes.isEmpty() && warehouseGroups.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("无需清空"),
            QStringLiteral("当前没有扫码记录或箱号。"));
        return;
    }

    const QMessageBox::StandardButton answer = QMessageBox::warning(
        this, QStringLiteral("确认清空本次装箱数据"),
        QStringLiteral("将清空所有扫码记录、箱号和分仓组。\n"
                       "装箱计划与FNSKU索引表会保留。\n\n"
                       "此操作无法撤销，是否继续？"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;

    clearRecords();
    focusPackingInput();
}

void MainWindow::confirmClearPackingPlan()
{
    if (packingPlan.isEmpty())
        return;

    const auto answer = QMessageBox::question(this, QStringLiteral("清除装箱计划"),
        QStringLiteral("清除当前装箱计划？扫码记录、箱号和封箱信息会保留。"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;

    QVector<PackingPlanItem> previousPlan;
    previousPlan.swap(packingPlan);
    if (!saveSessionState()) {
        previousPlan.swap(packingPlan);
        QMessageBox::warning(this, QStringLiteral("清除失败"),
            QStringLiteral("无法保存清除结果，原装箱计划已保留。请检查保存目录后重试。"));
        return;
    }

    rebuildPackingPlan();
    activePackingPlanScrollArea()->verticalScrollBar()->setValue(0);
    focusPackingInput();
}

bool MainWindow::saveSessionState()
{
    if (restoringSession)
        return true;

    QJsonObject root;
    root.insert(QStringLiteral("formatVersion"), 4);
    root.insert(QStringLiteral("packingMode"), static_cast<int>(packingMode));
    root.insert(QStringLiteral("savedAt"), QDateTime::currentDateTime().toString(Qt::ISODateWithMs));
    root.insert(QStringLiteral("currentBoxIndex"), currentBoxIndex);

    QJsonArray boxArray;
    for (const QString &box : std::as_const(boxes))
        boxArray.append(box);
    root.insert(QStringLiteral("boxes"), boxArray);

    QJsonArray recordArray;
    for (const ScanRecord &record : std::as_const(records)) {
        QJsonObject value;
        value.insert(QStringLiteral("fnsku"), record.fnsku);
        value.insert(QStringLiteral("sku"), record.sku);
        value.insert(QStringLiteral("title"), record.title);
        value.insert(QStringLiteral("box"), record.box);
        value.insert(QStringLiteral("scannedAt"), record.scannedAt.toString(Qt::ISODateWithMs));
        value.insert(QStringLiteral("packingMode"), record.packingMode);
        value.insert(QStringLiteral("warehouseGroup"), record.warehouseGroup);
        value.insert(QStringLiteral("warehouseSlot"), record.warehouseSlot);
        recordArray.append(value);
    }
    root.insert(QStringLiteral("records"), recordArray);

    QJsonArray planArray;
    for (const PackingPlanItem &item : std::as_const(packingPlan)) {
        QJsonObject value;
        value.insert(QStringLiteral("sku"), item.sku);
        value.insert(QStringLiteral("fnsku"), item.fnsku);
        value.insert(QStringLiteral("plannedQuantity"), item.plannedQuantity);
        planArray.append(value);
    }
    root.insert(QStringLiteral("packingPlan"), planArray);

    QJsonArray groupArray;
    for (const WarehouseGroup &group : std::as_const(warehouseGroups)) {
        QJsonObject value;
        value.insert(QStringLiteral("number"), group.number);
        QJsonArray groupBoxes;
        for (const QString &box : group.boxIds) groupBoxes.append(box);
        value.insert(QStringLiteral("boxes"), groupBoxes);
        value.insert(QStringLiteral("completed"), group.completed);
        groupArray.append(value);
    }
    root.insert(QStringLiteral("warehouseGroups"), groupArray);
    const auto serializeSeals = [](const QHash<QString, BoxSealInfo> &boxSeals) {
        QJsonObject result;
        for (auto it = boxSeals.cbegin(); it != boxSeals.cend(); ++it) {
            QJsonObject info;
            info.insert(QStringLiteral("weightKg"), it.value().weightKg);
            info.insert(QStringLiteral("dimensions"), it.value().dimensions);
            info.insert(QStringLiteral("sealedAt"), it.value().sealedAt.toString(Qt::ISODateWithMs));
            result.insert(it.key(), info);
        }
        return result;
    };
    root.insert(QStringLiteral("sealedBoxes"), serializeSeals(sealedBoxes));
    if (!reopenedBoxes.isEmpty())
        root.insert(QStringLiteral("reopenedBoxes"), serializeSeals(reopenedBoxes));

    const QString path = QDir(dataDirectory()).filePath(QStringLiteral("packing_autosave.json"));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Compact);
    return file.write(data) == data.size() && file.commit();
}

void MainWindow::restoreSessionState()
{
    const QString path = QDir(dataDirectory()).filePath(QStringLiteral("packing_autosave.json"));
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
        return;

    restoringSession = true;
    const QJsonObject root = document.object();
    const int formatVersion = root.value(QStringLiteral("formatVersion")).toInt(1);
    boxes.clear();
    records.clear();
    sealedBoxes.clear();
    reopenedBoxes.clear();
    sealEditingBox.clear();
    packingPlan.clear();
    warehouseGroups.clear();
    packingMode = static_cast<PackingMode>(root.value(QStringLiteral("packingMode")).toInt(0));

    for (const QJsonValue &value : root.value(QStringLiteral("boxes")).toArray()) {
        const QString box = value.toString().trimmed();
        if (!box.isEmpty() && !boxes.contains(box))
            boxes.append(box);
    }

    for (const QJsonValue &value : root.value(QStringLiteral("records")).toArray()) {
        const QJsonObject object = value.toObject();
        const QString fnsku = object.value(QStringLiteral("fnsku")).toString().trimmed();
        const QString box = object.value(QStringLiteral("box")).toString().trimmed();
        if (fnsku.isEmpty() || box.isEmpty())
            continue;
        QDateTime scannedAt = QDateTime::fromString(
            object.value(QStringLiteral("scannedAt")).toString(), Qt::ISODateWithMs);
        if (!scannedAt.isValid())
            scannedAt = QDateTime::currentDateTime();
        ScanRecord record{fnsku,
                          object.value(QStringLiteral("sku")).toString(),
                          object.value(QStringLiteral("title")).toString(),
                          box, scannedAt};
        record.packingMode = object.value(QStringLiteral("packingMode")).toInt(0);
        record.warehouseGroup = object.value(QStringLiteral("warehouseGroup")).toInt(0);
        record.warehouseSlot = object.value(QStringLiteral("warehouseSlot")).toInt(0);
        records.append(record);
        if (!boxes.contains(box))
            boxes.append(box);
    }

    for (const QJsonValue &value : root.value(QStringLiteral("packingPlan")).toArray()) {
        const QJsonObject object = value.toObject();
        const QString sku = object.value(QStringLiteral("sku")).toString().trimmed();
        const QString fnsku = object.value(QStringLiteral("fnsku")).toString().trimmed();
        const int planned = object.value(QStringLiteral("plannedQuantity")).toInt();
        if (!sku.isEmpty() && !fnsku.isEmpty() && planned > 0)
            packingPlan.append({sku, fnsku, planned});
    }

    for (const QJsonValue &value : root.value(QStringLiteral("warehouseGroups")).toArray()) {
        const QJsonObject object = value.toObject();
        WarehouseGroup group;
        group.number = object.value(QStringLiteral("number")).toInt();
        for (const QJsonValue &boxValue : object.value(QStringLiteral("boxes")).toArray()) {
            const QString box = boxValue.toString().trimmed();
            if (!box.isEmpty() && !group.boxIds.contains(box)) {
                group.boxIds.append(box);
                if (!boxes.contains(box))
                    boxes.append(box);
            }
        }

        bool completionCandidate = false;
        if (formatVersion >= 3 || object.contains(QStringLiteral("completed"))) {
            completionCandidate = object.value(QStringLiteral("completed")).toBool(false);
        } else {
            // Legacy v2 used a template box. Preserve its data, but only migrate
            // a group that had all five boxes verified and is still balanced.
            QSet<QString> legacyVerifiedBoxes;
            for (const QJsonValue &boxValue : object.value(QStringLiteral("verifiedBoxes")).toArray()) {
                const QString box = boxValue.toString().trimmed();
                if (!box.isEmpty())
                    legacyVerifiedBoxes.insert(box);
            }
            completionCandidate = object.value(QStringLiteral("templateLocked")).toBool(false)
                && group.boxIds.size() == 5;
            for (const QString &box : std::as_const(group.boxIds))
                completionCandidate = completionCandidate && legacyVerifiedBoxes.contains(box);
        }

        int itemTotal = 0;
        for (const QString &box : std::as_const(group.boxIds)) {
            const QHash<QString, int> counts = countsForBox(box);
            for (int quantity : counts)
                itemTotal += quantity;
        }
        group.completed = completionCandidate && group.boxIds.size() == 5
            && itemTotal > 0 && warehouseMismatchText(group).isEmpty();
        if (group.number > 0)
            warehouseGroups.append(group);
    }

    // Group membership is derived from the saved box map. This also repairs
    // older autosaves whose per-record group/slot fields were absent or stale.
    for (ScanRecord &record : records) {
        if (WarehouseGroup *group = warehouseGroupForBox(record.box)) {
            record.packingMode = static_cast<int>(PackingMode::Warehouse);
            record.warehouseGroup = group->number;
            record.warehouseSlot = group->boxIds.indexOf(record.box) + 1;
        }
    }

    const auto restoreSeals = [this](const QJsonObject &seals) {
        QHash<QString, BoxSealInfo> result;
        for (auto it = seals.constBegin(); it != seals.constEnd(); ++it) {
            const QJsonObject info = it.value().toObject();
            const double weight = info.value(QStringLiteral("weightKg")).toDouble();
            const QString dimensions = info.value(QStringLiteral("dimensions")).toString();
            if (boxes.contains(it.key()) && std::isfinite(weight) && weight > 0 && weight <= 100000
                && (dimensions == QLatin1String("40x40x60") || dimensions == QLatin1String("30x40x60"))) {
                result.insert(it.key(), {weight, dimensions,
                    QDateTime::fromString(info.value(QStringLiteral("sealedAt")).toString(), Qt::ISODateWithMs)});
            }
        }
        return result;
    };
    sealedBoxes = restoreSeals(root.value(QStringLiteral("sealedBoxes")).toObject());
    if (packingMode == PackingMode::Warehouse) {
        for (WarehouseGroup &group : warehouseGroups) {
            if (warehouseGroupSealed(group) && warehouseMismatchText(group).isEmpty()) {
                group.completed = true;
            } else {
                // Legacy completed groups remain locked and can fill in all
                // five seals together; incomplete seals must not lock one box.
                for (const QString &box : group.boxIds)
                    sealedBoxes.remove(box);
            }
        }
    }
    reopenedBoxes = restoreSeals(root.value(QStringLiteral("reopenedBoxes")).toObject());
    for (auto it = reopenedBoxes.begin(); it != reopenedBoxes.end();) {
        if (isBoxLocked(it.key()))
            it = reopenedBoxes.erase(it);
        else
            ++it;
    }

    currentBoxIndex = root.value(QStringLiteral("currentBoxIndex")).toInt(-1);
    if (boxes.isEmpty()) {
        currentBoxIndex = -1;
        activeBoxDisplay()->clear();
    } else {
        currentBoxIndex = qBound(0, currentBoxIndex, boxes.size() - 1);
        if (packingMode == PackingMode::Loose) {
            activeBoxDisplay()->setPlainText(boxes.at(currentBoxIndex));
            activeBoxDisplay()->setAlignment(Qt::AlignCenter);
        }
    }
    rebuildHistory();
    rebuildPackingPlan();
    updateModeUi();
    restoringSession = false;

    if (!records.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("数据已恢复"),
            QStringLiteral("已自动恢复 %1 条扫码记录、%2 个箱号。")
                .arg(records.size()).arg(boxes.size()));
    }
}

void MainWindow::rebuildPackingPlan()
{
    const bool hasPlan = !packingPlan.isEmpty();
    clearPackingPlanButton->setEnabled(hasPlan);
    warehouseClearPackingPlanButton->setEnabled(hasPlan);

    QVBoxLayout *targetLayout = activePackingPlanLayout();
    QWidget *targetContents = activePackingPlanContents();
    if (!targetLayout || !targetContents)
        return;
    while (targetLayout->count() > 1) {
        QLayoutItem *item = targetLayout->takeAt(0);
        if (item->widget()) delete item->widget();
        delete item;
    }

    QHash<QString, int> scannedByFnsku;
    QHash<QString, QDateTime> latestScanByFnsku;
    for (const ScanRecord &record : records) {
        if (!record.fnsku.trimmed().isEmpty()) {
            const QString key = record.fnsku.trimmed().toUpper();
            ++scannedByFnsku[key];
            if (!latestScanByFnsku.value(key).isValid() || record.scannedAt > latestScanByFnsku.value(key))
                latestScanByFnsku[key] = record.scannedAt;
        }
    }

    QVector<int> displayOrder;
    for (int i = 0; i < packingPlan.size(); ++i) displayOrder.append(i);
    std::stable_sort(displayOrder.begin(), displayOrder.end(),
        [this, &latestScanByFnsku](int left, int right) {
            const QDateTime leftTime = latestScanByFnsku.value(packingPlan.at(left).fnsku.toUpper());
            const QDateTime rightTime = latestScanByFnsku.value(packingPlan.at(right).fnsku.toUpper());
            if (leftTime.isValid() != rightTime.isValid()) return leftTime.isValid();
            return leftTime.isValid() && leftTime > rightTime;
        });

    QSet<QString> plannedFnskus;
    for (const PackingPlanItem &item : std::as_const(packingPlan))
        plannedFnskus.insert(item.fnsku.trimmed().toUpper());

    QStringList unplannedFnskus;
    for (auto it = scannedByFnsku.constBegin(); it != scannedByFnsku.constEnd(); ++it) {
        if (!plannedFnskus.contains(it.key()))
            unplannedFnskus.append(it.key());
    }
    std::sort(unplannedFnskus.begin(), unplannedFnskus.end(),
        [&latestScanByFnsku](const QString &left, const QString &right) {
            return latestScanByFnsku.value(left) > latestScanByFnsku.value(right);
        });

    if (!hasPlan) {
        const bool hasScans = !unplannedFnskus.isEmpty();
        auto *empty = new QLabel(hasScans
            ? QStringLiteral("暂无装箱计划\n以下为已扫码商品")
            : QStringLiteral("暂无装箱计划\n\n导入计划后，可查看每款商品\n的装箱进度和数量差异。"), targetContents);
        empty->setAlignment(Qt::AlignCenter);
        empty->setWordWrap(true);
        empty->setStyleSheet(hasScans
            ? QStringLiteral("color:#64748b; font-size:13px; padding:10px 4px;")
            : QStringLiteral("color:#94a3b8; font-size:12px; padding:40px 10px;"));
        targetLayout->insertWidget(0, empty);
    }
    for (const QString &fnsku : std::as_const(unplannedFnskus)) {
        const ProductIndexRecord indexed = productIndex.value(fnsku);
        QString displaySku = !indexed.msku.trimmed().isEmpty()
            ? indexed.msku.trimmed() : indexed.sku.trimmed();
        if (displaySku.isEmpty()) {
            for (int i = records.size() - 1; i >= 0; --i) {
                if (records.at(i).fnsku.trimmed().compare(fnsku, Qt::CaseInsensitive) == 0) {
                    displaySku = records.at(i).sku.trimmed();
                    break;
                }
            }
        }
        if (displaySku.isEmpty())
            displaySku = QStringLiteral("未知SKU");

        auto *card = new QWidget(targetContents);
        card->setObjectName(QStringLiteral("unplannedCard"));
        card->setAttribute(Qt::WA_StyledBackground, true);
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(3);

        auto *skuLabel = new QLabel(displaySku, card);
        QFont skuFont = skuLabel->font();
        skuFont.setBold(true);
        skuLabel->setFont(skuFont);
        skuLabel->setWordWrap(true);
        layout->addWidget(skuLabel);
        auto *packed = new QLabel(QStringLiteral("FNSKU：%1\n已装：%2")
            .arg(fnsku).arg(scannedByFnsku.value(fnsku)), card);
        packed->setWordWrap(true);
        layout->addWidget(packed);
        if (hasPlan) {
            auto *warningLabel = new QLabel(QStringLiteral("未在装箱计划内"), card);
            warningLabel->setStyleSheet(QStringLiteral("color:#c28a49; font-size:11px; font-weight:500;"));
            layout->addWidget(warningLabel);
        }
        card->setStyleSheet(QStringLiteral(
            "QWidget#unplannedCard { %1 border-radius:8px; } "
            "QWidget#unplannedCard QLabel { background-color:transparent; border:none; }")
            .arg(hasPlan
                ? QStringLiteral("background-color:#fff8f0; border:1px solid #f4ddc4; border-left:3px solid #edb36c;")
                : QStringLiteral("background-color:white; border:1px solid #dce5ef;")));
        targetLayout->insertWidget(targetLayout->count() - 1, card);
    }

    for (int planIndex : displayOrder) {
        const PackingPlanItem &item = packingPlan.at(planIndex);
        const int scanned = scannedByFnsku.value(item.fnsku.toUpper());
        const int difference = scanned - item.plannedQuantity;
        const QString differenceText = difference > 0
            ? QStringLiteral("+%1").arg(difference)
            : QString::number(difference);
        const bool quantityMatches = scanned == item.plannedQuantity;
        auto *card = new QPushButton(targetContents);
        card->setObjectName(QStringLiteral("planCard"));
        card->setAttribute(Qt::WA_StyledBackground, true);
        card->setCursor(Qt::PointingHandCursor);
        card->setToolTip(QStringLiteral("点击查看该款装入了哪些箱子"));
        auto *layout = new QVBoxLayout(card);
        layout->setContentsMargins(8, 6, 8, 6);
        layout->setSpacing(3);
        auto *skuLabel = new QLabel(item.sku, card);
        QFont font = skuLabel->font();
        font.setBold(true);
        skuLabel->setFont(font);
        skuLabel->setWordWrap(true);
        skuLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(skuLabel);
        auto *differenceLabel = new QLabel(
            QStringLiteral("计划：%1　已装：%2　差额：%3")
                .arg(item.plannedQuantity).arg(scanned).arg(differenceText), card);
        differenceLabel->setWordWrap(true);
        differenceLabel->setStyleSheet(quantityMatches
            ? QStringLiteral("color:#16833a;") : QStringLiteral("color:#7a5b00;"));
        differenceLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        layout->addWidget(differenceLabel);
        const QString background = quantityMatches ? QStringLiteral("#ffffff") : QStringLiteral("#fffbeb");
        const QString border = quantityMatches ? QStringLiteral("#d9dee7") : QStringLiteral("#f0dda1");
        card->setStyleSheet(QStringLiteral(
            "QPushButton#planCard { text-align:left; background-color:%1; border:1px solid %2; border-radius:8px; } "
            "QPushButton#planCard:hover { border:2px solid #2878c8; } "
            "QPushButton#planCard:pressed { background-color:#e8f2ff; } "
            "QPushButton#planCard QLabel { background-color:transparent; border:none; }")
            .arg(background, border));
        const QString sku = item.sku;
        const QString fnsku = item.fnsku;
        connect(card, &QPushButton::clicked, this, [this, sku, fnsku] {
            showPackingLocations(sku, fnsku);
        });
        targetLayout->insertWidget(targetLayout->count() - 1, card);
    }
}

void MainWindow::showPackingLocations(const QString &sku, const QString &fnsku)
{
    QStringList boxOrder;
    QMap<QString, int> boxCounts;
    for (const ScanRecord &record : std::as_const(records)) {
        if (record.fnsku.trimmed().compare(fnsku.trimmed(), Qt::CaseInsensitive) != 0)
            continue;
        if (!boxCounts.contains(record.box)) boxOrder.append(record.box);
        ++boxCounts[record.box];
    }

    auto *dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("装箱位置明细"));
    dialog->resize(430, 360);

    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(18, 16, 18, 16);
    layout->setSpacing(10);

    auto *skuLabel = new QLabel(QStringLiteral("SKU：%1").arg(sku), dialog);
    QFont titleFont = skuLabel->font();
    titleFont.setPointSize(14);
    titleFont.setBold(true);
    skuLabel->setFont(titleFont);
    skuLabel->setWordWrap(true);
    layout->addWidget(skuLabel);

    auto *fnskuLabel = new QLabel(QStringLiteral("FNSKU：%1").arg(fnsku), dialog);
    fnskuLabel->setStyleSheet(QStringLiteral("color:#526579; font-size:13px;"));
    layout->addWidget(fnskuLabel);

    int total = 0;
    auto *list = new QListWidget(dialog);
    list->setAlternatingRowColors(true);
    list->setStyleSheet(QStringLiteral(
        "QListWidget { background:#ffffff; border:1px solid #b9c8d8; border-radius:6px; font-size:16px; }"
        "QListWidget::item { padding:10px 12px; }"));
    for (const QString &box : std::as_const(boxOrder)) {
        const int count = boxCounts.value(box);
        total += count;
        list->addItem(QStringLiteral("箱号：%1                         %2 件").arg(box).arg(count));
    }
    if (boxOrder.isEmpty()) {
        auto *emptyItem = new QListWidgetItem(QStringLiteral("该款当前尚未装入任何箱子"), list);
        emptyItem->setTextAlignment(Qt::AlignCenter);
        emptyItem->setForeground(QColor(QStringLiteral("#7a5b00")));
    }
    layout->addWidget(list, 1);

    auto *totalLabel = new QLabel(QStringLiteral("涉及箱数：%1 个    已装合计：%2 件")
        .arg(boxOrder.size()).arg(total), dialog);
    QFont totalFont = totalLabel->font();
    totalFont.setPointSize(14);
    totalFont.setBold(true);
    totalLabel->setFont(totalFont);
    totalLabel->setStyleSheet(QStringLiteral("color:#0d47a1;"));
    layout->addWidget(totalLabel);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->open();
}

void MainWindow::exportPackingPlanTemplate()
{
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("输出装箱计划模板"),
        QStringLiteral("装箱计划模板.xlsx"), QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".xlsx"), Qt::CaseInsensitive)) path += QStringLiteral(".xlsx");
    const QVector<QStringList> rows{{
        QStringLiteral("SKU"), QStringLiteral("计划数量"), QStringLiteral("FNSKU"),
        QStringLiteral("实际总数量"), QStringLiteral("装箱数量"), QStringLiteral("箱子编号"),
        QStringLiteral("时间戳"), QStringLiteral("差异数量")}};
    if (!writeSimpleXlsx(path, QStringLiteral("装箱计划"), rows)) {
        QMessageBox::critical(this, QStringLiteral("输出失败"), QStringLiteral("无法写入装箱计划模板。"));
        return;
    }
    QMessageBox::information(this, QStringLiteral("输出成功"),
        QStringLiteral("模板已保存，请填写 SKU 和数量后再导入。"));
}

void MainWindow::importPackingPlan()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入装箱计划"), QString(),
        QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty()) return;
    QString error;
    const QVector<QStringList> rows = readSimpleXlsx(path, &error);
    if (!error.isEmpty() || rows.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
            error.isEmpty() ? QStringLiteral("装箱计划为空。") : error);
        return;
    }
    if (rows.first().value(0).trimmed().compare(QStringLiteral("SKU"), Qt::CaseInsensitive) != 0 ||
        rows.first().value(1).trimmed() != QStringLiteral("数量")) {
        QMessageBox::warning(this, QStringLiteral("格式错误"),
            QStringLiteral("第一行必须是“SKU”和“数量”，请使用输出的模板填写。"));
        return;
    }

    QHash<QString, ProductIndexRecord> indexedSkus;
    for (const ProductIndexRecord &product : std::as_const(productIndex)) {
        if (!product.sku.trimmed().isEmpty()) indexedSkus.insert(product.sku.trimmed().toUpper(), product);
        if (!product.msku.trimmed().isEmpty()) indexedSkus.insert(product.msku.trimmed().toUpper(), product);
    }
    if (indexedSkus.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("缺少索引"),
            QStringLiteral("当前索引表没有 SKU 数据，请先点击“更新索引表”。"));
        return;
    }

    QStringList order;
    QHash<QString, int> quantities;
    QHash<QString, QString> displaySkus;
    QStringList missing, invalidRows;
    for (int r = 1; r < rows.size(); ++r) {
        const QString inputSku = rows.at(r).value(0).trimmed();
        const QString quantityText = rows.at(r).value(1).trimmed();
        if (inputSku.isEmpty() && quantityText.isEmpty()) continue;
        bool ok = false;
        const int quantity = quantityText.toInt(&ok);
        if (inputSku.isEmpty() || !ok || quantity <= 0) {
            invalidRows.append(QString::number(r + 1));
            continue;
        }
        const QString key = inputSku.toUpper();
        if (!indexedSkus.contains(key)) {
            if (!missing.contains(inputSku)) missing.append(inputSku);
            continue;
        }
        const ProductIndexRecord matchedProduct = indexedSkus.value(key);
        const QString fnskuKey = matchedProduct.fnsku.trimmed().toUpper();
        if (fnskuKey.isEmpty()) {
            if (!missing.contains(inputSku)) missing.append(inputSku);
            continue;
        }
        if (!quantities.contains(fnskuKey)) {
            order.append(fnskuKey);
            displaySkus.insert(fnskuKey, !matchedProduct.msku.trimmed().isEmpty()
                ? matchedProduct.msku.trimmed() : matchedProduct.sku.trimmed());
        }
        quantities[fnskuKey] += quantity;
    }
    if (order.isEmpty()) {
        QString detail = QStringLiteral("没有可导入的有效 SKU。\n请确认 SKU 已存在于索引表，数量为正整数。");
        if (!missing.isEmpty()) detail += QStringLiteral("\n未找到：%1").arg(missing.mid(0, 10).join(QStringLiteral("、")));
        QMessageBox::warning(this, QStringLiteral("导入失败"), detail);
        return;
    }

    packingPlan.clear();
    for (const QString &key : order)
        packingPlan.append({displaySkus.value(key), key, quantities.value(key)});
    rebuildPackingPlan();
    saveSessionState();
    activePackingPlanScrollArea()->verticalScrollBar()->setValue(0);

    QString result = QStringLiteral("已导入 %1 个 SKU，历史扫码数量已自动扣减。").arg(packingPlan.size());
    if (!missing.isEmpty()) result += QStringLiteral("\n%1 个 SKU 未在索引表中，已跳过：%2")
        .arg(missing.size()).arg(missing.mid(0, 10).join(QStringLiteral("、")));
    if (!invalidRows.isEmpty()) result += QStringLiteral("\n数量无效的行已跳过：%1").arg(invalidRows.join(QStringLiteral("、")));
    QMessageBox::information(this, QStringLiteral("导入完成"), result);
}

void MainWindow::importUnifiedPackingPlan()
{
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("导入装箱计划"), QString(), QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty()) return;

    QString error;
    const QVector<QStringList> rows = readSimpleXlsx(path, &error);
    if (!error.isEmpty() || rows.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("导入失败"),
            error.isEmpty() ? QStringLiteral("装箱计划为空。") : error);
        return;
    }

    const QStringList headers = rows.first();
    auto column = [&headers](const QString &name) {
        for (int i = 0; i < headers.size(); ++i) {
            if (headers.at(i).trimmed().compare(name, Qt::CaseInsensitive) == 0) return i;
        }
        return -1;
    };
    const int skuCol = column(QStringLiteral("SKU"));
    int planCol = column(QStringLiteral("计划数量"));
    if (planCol < 0) planCol = column(QStringLiteral("数量"));
    const int fnskuCol = column(QStringLiteral("FNSKU"));
    if (skuCol < 0 || planCol < 0) {
        QMessageBox::warning(this, QStringLiteral("格式错误"),
            QStringLiteral("表格必须包含“SKU”和“计划数量”两列。旧模板的“数量”列也可兼容。"));
        return;
    }

    QHash<QString, ProductIndexRecord> indexedSkus;
    for (const ProductIndexRecord &product : std::as_const(productIndex)) {
        if (!product.sku.trimmed().isEmpty()) indexedSkus.insert(product.sku.trimmed().toUpper(), product);
        if (!product.msku.trimmed().isEmpty()) indexedSkus.insert(product.msku.trimmed().toUpper(), product);
    }

    QVector<PackingPlanItem> imported;
    QStringList missing;
    QStringList invalidRows;
    for (int r = 1; r < rows.size(); ++r) {
        const QStringList &cells = rows.at(r);
        const QString inputSku = cells.value(skuCol).trimmed();
        const QString quantityText = cells.value(planCol).trimmed();
        const QString inputFnsku = fnskuCol >= 0 ? cells.value(fnskuCol).trimmed().toUpper() : QString();
        if (inputSku.isEmpty() && quantityText.isEmpty() && inputFnsku.isEmpty()) continue;

        bool ok = false;
        const int quantity = quantityText.toInt(&ok);
        if (inputSku.isEmpty() || !ok || quantity <= 0) {
            invalidRows.append(QString::number(r + 1));
            continue;
        }

        ProductIndexRecord matched;
        QString fnsku = inputFnsku;
        if (!fnsku.isEmpty()) matched = productIndex.value(fnsku);
        if (fnsku.isEmpty()) {
            matched = indexedSkus.value(inputSku.toUpper());
            fnsku = matched.fnsku.trimmed().toUpper();
        }
        if (fnsku.isEmpty()) {
            if (!missing.contains(inputSku)) missing.append(inputSku);
            continue;
        }

        // Keep every source row in its original position; do not aggregate or sort here.
        imported.append({inputSku, fnsku, quantity});
    }

    if (imported.isEmpty()) {
        QString detail = QStringLiteral("没有可导入的有效计划行。请检查 SKU、计划数量和索引表。");
        if (!missing.isEmpty()) detail += QStringLiteral("\n未找到：%1").arg(missing.mid(0, 10).join(QStringLiteral("、")));
        QMessageBox::warning(this, QStringLiteral("导入失败"), detail);
        return;
    }
    if (packingMode == PackingMode::Warehouse) {
        QString planError;
        if (!validateWarehousePlan(imported, &planError)) {
            QMessageBox::warning(this, QStringLiteral("无法导入分仓计划"), planError);
            return;
        }
    }

    packingPlan = imported;
    rebuildPackingPlan();
    saveSessionState();
    activePackingPlanScrollArea()->verticalScrollBar()->setValue(0);

    QString result = QStringLiteral("已按表格原始顺序导入 %1 行装箱计划。").arg(packingPlan.size());
    if (!missing.isEmpty()) result += QStringLiteral("\n%1 个 SKU 未在索引表中找到，已跳过：%2")
        .arg(missing.size()).arg(missing.mid(0, 10).join(QStringLiteral("、")));
    if (!invalidRows.isEmpty()) result += QStringLiteral("\n无效行已跳过：%1").arg(invalidRows.join(QStringLiteral("、")));
    QMessageBox::information(this, QStringLiteral("导入完成"), result);
}

void MainWindow::exportUnifiedPackingList()
{
    if (packingPlan.isEmpty() && records.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前没有装箱计划或扫码数据。"));
        return;
    }
    if (packingMode == PackingMode::Warehouse) {
        QStringList errors;
        QString planError;
        if (!packingPlan.isEmpty() && !validateWarehousePlan(packingPlan, &planError))
            errors.append(planError);
        if (warehouseGroups.isEmpty())
            errors.append(QStringLiteral("尚未创建分仓组"));
        for (const WarehouseGroup &group : std::as_const(warehouseGroups)) {
            const QString mismatch = warehouseMismatchText(group);
            if (!group.completed)
                errors.append(QStringLiteral("第 %1 组尚未完成五箱校验和封箱。").arg(group.number));
            if (group.completed && !warehouseGroupSealed(group))
                errors.append(QStringLiteral("第 %1 组尚未填写5箱重量与箱规，请在左侧组卡片补录。").arg(group.number));
            if (!mismatch.isEmpty())
                errors.append(QStringLiteral("第 %1 组校验失败：\n%2")
                    .arg(group.number).arg(mismatch));
        }

        for (const ScanRecord &record : std::as_const(records)) {
            const WarehouseGroup *group = warehouseGroupForBox(record.box);
            const int expectedSlot = group ? group->boxIds.indexOf(record.box) + 1 : 0;
            if (!group || record.warehouseGroup != group->number
                || record.warehouseSlot != expectedSlot) {
                errors.append(QStringLiteral("箱号 %1 的分仓组/箱位信息异常").arg(record.box));
                break;
            }
        }
        if (!errors.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("分仓数据不能输出"),
                QStringLiteral("必须完成所有五箱组并保持五箱完全一致：\n%1")
                    .arg(errors.join(QLatin1Char('\n'))));
            return;
        }
    }

    QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("输出装箱单"),
        QStringLiteral("装箱单_%1.xlsx").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")),
        QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty()) return;
    if (!path.endsWith(QStringLiteral(".xlsx"), Qt::CaseInsensitive)) path += QStringLiteral(".xlsx");

    struct ActualSummary {
        QString sku;
        QString fnsku;
        QStringList boxOrder;
        QMap<QString, int> boxCounts;
        QDateTime latestTime;
    };
    QMap<QString, ActualSummary> actuals;
    QStringList actualOrder;
    for (const ScanRecord &record : std::as_const(records)) {
        const QString key = record.fnsku.trimmed().toUpper();
        if (key.isEmpty()) continue;
        if (!actuals.contains(key)) {
            ActualSummary summary;
            const ProductIndexRecord indexed = productIndex.value(key);
            summary.sku = !indexed.msku.trimmed().isEmpty() ? indexed.msku.trimmed()
                : (!indexed.sku.trimmed().isEmpty() ? indexed.sku.trimmed() : record.sku.trimmed());
            summary.fnsku = record.fnsku.trimmed();
            actuals.insert(key, summary);
            actualOrder.append(key);
        }
        ActualSummary &summary = actuals[key];
        if (!summary.boxCounts.contains(record.box)) summary.boxOrder.append(record.box);
        ++summary.boxCounts[record.box];
        if (!summary.latestTime.isValid() || record.scannedAt > summary.latestTime)
            summary.latestTime = record.scannedAt;
    }

    QVector<QStringList> outputRows;
    outputRows.append({QStringLiteral("SKU"), QStringLiteral("计划数量"), QStringLiteral("FNSKU"),
        QStringLiteral("实际总数量"), QStringLiteral("装箱数量"), QStringLiteral("箱子编号"),
        QStringLiteral("时间戳"), QStringLiteral("差异数量"), QStringLiteral("装箱模式"),
        QStringLiteral("分仓组信息"), QStringLiteral("箱重(kg)"), QStringLiteral("箱规(cm)"),
        QStringLiteral("封箱状态"), QStringLiteral("封箱时间")});

    QSet<QString> plannedFnskus;
    auto appendRow = [this, &outputRows](const QString &sku, int planned, const QString &fnsku,
                                        const ActualSummary *summary) {
        QStringList counts;
        int actualTotal = 0;
        QStringList boxes;
        QString timestamp;
        QStringList groupInformation;
        QStringList weights, dimensions, sealStates, sealTimes;
        if (summary) {
            boxes = summary->boxOrder;
            for (const QString &box : summary->boxOrder) {
                if (sealedBoxes.contains(box)) {
                    const BoxSealInfo info = sealedBoxes.value(box);
                    weights.append(QString::number(info.weightKg, 'f', 3));
                    dimensions.append(info.dimensions);
                    sealStates.append(QStringLiteral("已封箱"));
                    sealTimes.append(info.sealedAt.isValid()
                        ? info.sealedAt.toString(Qt::ISODateWithMs) : QStringLiteral("-"));
                } else {
                    weights.append(QStringLiteral("-"));
                    dimensions.append(QStringLiteral("-"));
                    sealStates.append(QStringLiteral("未封箱"));
                    sealTimes.append(QStringLiteral("-"));
                }
                const int count = summary->boxCounts.value(box);
                counts.append(QString::number(count));
                actualTotal += count;
                const WarehouseGroup *group = warehouseGroupForBox(box);
                if (group) {
                    groupInformation.append(QStringLiteral("第%1组-%2")
                        .arg(group->number).arg(group->boxIds.indexOf(box) + 1));
                } else {
                    groupInformation.append(QString());
                }
            }
            if (summary->latestTime.isValid())
                timestamp = summary->latestTime.toString(QStringLiteral("yyyy/M/d HH:mm:ss"));
        }
        const int difference = actualTotal - planned;
        const QString differenceText = difference > 0
            ? QStringLiteral("+%1").arg(difference) : QString::number(difference);
        outputRows.append({sku, QString::number(planned), fnsku, QString::number(actualTotal),
            counts.join(' '), boxes.join(' '), timestamp, differenceText,
            packingMode == PackingMode::Warehouse ? QStringLiteral("分仓模式") : QStringLiteral("散货模式"),
            groupInformation.join(' '), weights.join(' '), dimensions.join(' '),
            sealStates.join(' '), sealTimes.join(' ')});
    };

    // Planned rows are emitted first and in exactly the same order as the imported workbook.
    for (const PackingPlanItem &item : std::as_const(packingPlan)) {
        const QString key = item.fnsku.trimmed().toUpper();
        plannedFnskus.insert(key);
        const auto it = actuals.constFind(key);
        appendRow(item.sku, item.plannedQuantity, item.fnsku,
                  it == actuals.cend() ? nullptr : &it.value());
    }
    // Products outside the plan are never inserted between planned rows; append them at the end.
    for (const QString &key : actualOrder) {
        if (plannedFnskus.contains(key)) continue;
        const ActualSummary &summary = actuals[key];
        appendRow(summary.sku, 0, summary.fnsku, &summary);
    }

    if (!writeSimpleXlsx(path, QStringLiteral("装箱计划"), outputRows)) {
        QMessageBox::critical(this, QStringLiteral("输出失败"), QStringLiteral("无法写入装箱单文件。"));
        return;
    }
    clearRecords();
    QMessageBox::information(this, QStringLiteral("输出成功"),
        QStringLiteral("装箱单已保存，包含计划差异、箱重、箱规和封箱状态。"));
}

void MainWindow::exportPackingList()
{
    if (records.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("提示"), QStringLiteral("当前没有可输出的扫码数据。"));
        return;
    }
    QString path = QFileDialog::getSaveFileName(this, QStringLiteral("输出装箱单"),
        QStringLiteral("装箱单_%1.xlsx").arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")),
        QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(".xlsx", Qt::CaseInsensitive))
        path += ".xlsx";

    QString sheet = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                    "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>";
    auto row = [&sheet](int number, const QStringList &values) {
        sheet += QString("<row r=\"%1\">").arg(number);
        for (int i = 0; i < values.size(); ++i) {
            const QString cell = QString(QChar('A' + i)) + QString::number(number);
            sheet += QString("<c r=\"%1\" t=\"inlineStr\"><is><t>%2</t></is></c>")
                         .arg(cell, xmlEscape(values.at(i)));
        }
        sheet += "</row>";
    };
    struct PackingSummary {
        QString sku;
        QString fnsku;
        QStringList boxOrder;
        QMap<QString, int> boxCounts;
        QDateTime latestTime;
    };
    QStringList summaryOrder;
    QMap<QString, PackingSummary> summaries;
    for (const auto &record : records) {
        const QString key = record.fnsku.trimmed().toUpper();
        if (!summaries.contains(key)) {
            PackingSummary summary;
            const ProductIndexRecord indexed = productIndex.value(key);
            summary.sku = !indexed.msku.trimmed().isEmpty()
                ? indexed.msku.trimmed()
                : (!indexed.sku.trimmed().isEmpty() ? indexed.sku.trimmed() : record.sku);
            summary.fnsku = record.fnsku;
            summaries.insert(key, summary);
            summaryOrder.append(key);
        }
        PackingSummary &summary = summaries[key];
        if (!summary.boxCounts.contains(record.box))
            summary.boxOrder.append(record.box);
        ++summary.boxCounts[record.box];
        if (!summary.latestTime.isValid() || record.scannedAt > summary.latestTime)
            summary.latestTime = record.scannedAt;
    }

    row(1, {QStringLiteral("SKU"), QStringLiteral("FNSKU"), QStringLiteral("总数量"),
            QStringLiteral("装箱数量"), QStringLiteral("箱子编号"), QStringLiteral("时间戳")});
    int rowNumber = 2;
    for (const QString &key : summaryOrder) {
        const PackingSummary &summary = summaries[key];
        QStringList packedCounts;
        int total = 0;
        for (const QString &box : summary.boxOrder) {
            const int count = summary.boxCounts.value(box);
            packedCounts.append(QString::number(count));
            total += count;
        }
        row(rowNumber++, {summary.sku, summary.fnsku, QString::number(total),
                          packedCounts.join(' '), summary.boxOrder.join(' '),
                          summary.latestTime.toString("yyyy/M/d")});
    }
    sheet += "</sheetData></worksheet>";

    QZipWriter zip(path);
    zip.setCompressionPolicy(QZipWriter::AutoCompress);
    zip.addFile("[Content_Types].xml", QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
        "<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
        "<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
        "<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
        "<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/></Types>"));
    zip.addFile("_rels/.rels", QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"));
    zip.addFile("xl/workbook.xml", QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
        "<sheets><sheet name=\"装箱单\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>"));
    zip.addFile("xl/_rels/workbook.xml.rels", QByteArray(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
        "<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>"));
    zip.addFile("xl/worksheets/sheet1.xml", sheet.toUtf8());
    zip.close();
    if (zip.status() != QZipWriter::NoError) {
        QMessageBox::critical(this, QStringLiteral("输出失败"), QStringLiteral("无法写入装箱单文件。"));
        return;
    }
    clearRecords();
    QMessageBox::information(this, QStringLiteral("输出成功"), QStringLiteral("装箱单已保存。"));
}

void MainWindow::loadPackingList()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("加载装箱单"), QString(),
        QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty()) return;
    QString error;
    const QVector<QStringList> rows = readSimpleXlsx(path, &error);
    if (!error.isEmpty() || rows.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("加载失败"),
            error.isEmpty() ? QStringLiteral("装箱单没有数据。") : error);
        return;
    }

    const QStringList headers = rows.first();
    auto column = [&headers](const QString &name) {
        for (int i = 0; i < headers.size(); ++i)
            if (headers.at(i).trimmed().compare(name, Qt::CaseInsensitive) == 0) return i;
        return -1;
    };
    const int skuCol = column(QStringLiteral("SKU"));
    int planCol = column(QStringLiteral("计划数量"));
    if (planCol < 0) planCol = column(QStringLiteral("数量"));
    const int fnskuCol = column(QStringLiteral("FNSKU"));
    int totalCol = column(QStringLiteral("实际总数量"));
    if (totalCol < 0) totalCol = column(QStringLiteral("总数量"));
    const int countCol = column(QStringLiteral("装箱数量"));
    const int boxCol = column(QStringLiteral("箱子编号"));
    const int timeCol = column(QStringLiteral("时间戳"));
    const int modeCol = column(QStringLiteral("装箱模式"));
    const int groupInfoCol = column(QStringLiteral("分仓组信息"));
    const int weightCol = column(QStringLiteral("箱重(kg)"));
    const int dimensionsCol = column(QStringLiteral("箱规(cm)"));
    const int sealStateCol = column(QStringLiteral("封箱状态"));
    const int sealedAtCol = column(QStringLiteral("封箱时间"));
    if (fnskuCol < 0 || countCol < 0 || boxCol < 0) {
        QMessageBox::warning(this, QStringLiteral("格式错误"),
            QStringLiteral("必须包含 FNSKU、装箱数量、箱子编号三列；各列可以自由调整位置。"));
        return;
    }

    QHash<QString, BoxSealInfo> loadedSeals;
    QSet<QString> loadedUnsealedBoxes;
    QVector<ScanRecord> loadedRecords;
    QStringList loadedBoxes;
    QVector<PackingPlanItem> loadedPlan;
    QMap<int, WarehouseGroup> loadedWarehouseGroups;
    QHash<QString, QString> loadedPositionForBox;
    QHash<QString, QString> loadedBoxForPosition;
    bool warehouseFile = false;
    QStringList unmatched, invalidRows, inconsistentRows;
    for (int r = 1; r < rows.size(); ++r) {
        const QStringList &cells = rows.at(r);
        if (modeCol >= 0 && cells.value(modeCol).trimmed() == QStringLiteral("分仓模式"))
            warehouseFile = true;
        const QString fnsku = cells.value(fnskuCol).trimmed().toUpper();
        if (planCol >= 0) {
            bool planOk = false;
            const int planned = cells.value(planCol).trimmed().toInt(&planOk);
            const QString planSku = cells.value(skuCol).trimmed();
            if (planOk && planned > 0 && !planSku.isEmpty() && !fnsku.isEmpty())
                loadedPlan.append({planSku, fnsku, planned});
        }
        if (fnsku.isEmpty()) continue;
        if (cells.value(countCol).trimmed().isEmpty() && cells.value(boxCol).trimmed().isEmpty())
            continue;
        const QStringList countTexts = cells.value(countCol).simplified().split(' ', Qt::SkipEmptyParts);
        const QStringList boxNumbers = cells.value(boxCol).simplified().split(' ', Qt::SkipEmptyParts);
        const QStringList groupTexts = groupInfoCol >= 0
            ? cells.value(groupInfoCol).simplified().split(' ', Qt::SkipEmptyParts)
            : QStringList();
        const bool rowWarehouse = (modeCol >= 0
            && cells.value(modeCol).trimmed() == QStringLiteral("分仓模式"))
            || !groupTexts.isEmpty();
        if (rowWarehouse)
            warehouseFile = true;
        QVector<int> counts;
        bool valid = !countTexts.isEmpty() && countTexts.size() == boxNumbers.size();
        int packedTotal = 0;
        for (const QString &text : countTexts) {
            bool ok = false;
            const int count = text.toInt(&ok);
            if (!ok || count <= 0) valid = false;
            counts.append(count);
            packedTotal += count;
        }
        QVector<int> rowGroupNumbers(boxNumbers.size(), 0);
        QVector<int> rowGroupSlots(boxNumbers.size(), 0);
        QHash<QString, QString> nextPositionForBox = loadedPositionForBox;
        QHash<QString, QString> nextBoxForPosition = loadedBoxForPosition;
        if (rowWarehouse) {
            if (groupTexts.size() != boxNumbers.size()) {
                valid = false;
            } else {
                for (int b = 0; b < boxNumbers.size(); ++b) {
                    const QRegularExpressionMatch match = QRegularExpression(
                        QStringLiteral("^第(\\d+)组-(\\d+)$")).match(groupTexts.at(b));
                    if (!match.hasMatch()) {
                        valid = false;
                        break;
                    }
                    const int groupNumber = match.captured(1).toInt();
                    const int groupSlot = match.captured(2).toInt();
                    const QString box = boxNumbers.at(b).trimmed();
                    const QString positionKey = QStringLiteral("%1:%2")
                        .arg(groupNumber).arg(groupSlot);
                    if (groupNumber <= 0 || groupSlot < 1 || groupSlot > 5 || box.isEmpty()
                        || (nextPositionForBox.contains(box)
                            && nextPositionForBox.value(box) != positionKey)
                        || (nextBoxForPosition.contains(positionKey)
                            && nextBoxForPosition.value(positionKey) != box)) {
                        valid = false;
                        break;
                    }
                    rowGroupNumbers[b] = groupNumber;
                    rowGroupSlots[b] = groupSlot;
                    nextPositionForBox.insert(box, positionKey);
                    nextBoxForPosition.insert(positionKey, box);
                }
            }
        }
        if (!valid) { invalidRows.append(QString::number(r + 1)); continue; }
        if (sealStateCol >= 0) {
            const auto tokens = [&cells](int column) {
                return cells.value(column).simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
            };
            const QStringList states = tokens(sealStateCol);
            const QStringList weights = tokens(weightCol);
            const QStringList dimensions = tokens(dimensionsCol);
            const QStringList times = tokens(sealedAtCol);
            QString sealError;
            if (states.size() != boxNumbers.size() || weights.size() != boxNumbers.size()
                || dimensions.size() != boxNumbers.size()
                || (sealedAtCol >= 0 && times.size() != boxNumbers.size())) {
                sealError = QStringLiteral("封箱状态、重量、箱规与箱号的个数不对应");
            } else {
                for (int index = 0; index < boxNumbers.size(); ++index) {
                    const QString box = boxNumbers.at(index);
                    const QString state = states.at(index);
                    if (state == QStringLiteral("未封箱")) {
                        if (loadedSeals.contains(box) || weights.at(index) != QLatin1String("-")
                            || dimensions.at(index) != QLatin1String("-")) {
                            sealError = QStringLiteral("箱号 %1 的封箱状态或重量、箱规互相矛盾").arg(box);
                            break;
                        }
                        loadedUnsealedBoxes.insert(box);
                    } else if (state == QStringLiteral("已封箱")) {
                        bool ok = false;
                        const double weight = weights.at(index).toDouble(&ok);
                        const QString size = dimensions.at(index);
                        const QDateTime sealedAt = QDateTime::fromString(times.value(index), Qt::ISODateWithMs);
                        if (!ok || !std::isfinite(weight) || weight <= 0 || weight > 100000
                            || (size != QLatin1String("40x40x60") && size != QLatin1String("30x40x60"))
                            || loadedUnsealedBoxes.contains(box)
                            || (times.value(index) != QLatin1String("-") && sealedAtCol >= 0 && !sealedAt.isValid())) {
                            sealError = QStringLiteral("箱号 %1 的已封箱信息无效或与其他行矛盾").arg(box);
                            break;
                        }
                        if (loadedSeals.contains(box)) {
                            const BoxSealInfo previous = loadedSeals.value(box);
                            if (std::abs(previous.weightKg - weight) > 0.000001 || previous.dimensions != size
                                || previous.sealedAt != sealedAt) {
                                sealError = QStringLiteral("箱号 %1 在不同行中的封箱信息不一致").arg(box);
                                break;
                            }
                        }
                        loadedSeals.insert(box, {weight, size, sealedAt});
                    } else {
                        sealError = QStringLiteral("箱号 %1 的封箱状态应为“已封箱”或“未封箱”").arg(box);
                        break;
                    }
                }
            }
            if (!sealError.isEmpty()) {
                QMessageBox::warning(this, QStringLiteral("封箱信息错误"),
                    QStringLiteral("第 %1 行：%2。\n当前装箱数据未作修改。").arg(r + 1).arg(sealError));
                return;
            }
        } else if ((weightCol >= 0 && !cells.value(weightCol).trimmed().isEmpty())
                   || (dimensionsCol >= 0 && !cells.value(dimensionsCol).trimmed().isEmpty())) {
            QMessageBox::warning(this, QStringLiteral("封箱信息不完整"),
                QStringLiteral("文件包含箱重或箱规，但缺少“封箱状态”列，当前装箱数据未作修改。"));
            return;
        }
        loadedPositionForBox = std::move(nextPositionForBox);
        loadedBoxForPosition = std::move(nextBoxForPosition);

        const ProductIndexRecord indexed = productIndex.value(fnsku);
        QString sku = !indexed.msku.trimmed().isEmpty()
            ? indexed.msku.trimmed() : indexed.sku.trimmed();
        if (sku.isEmpty()) sku = cells.value(skuCol).trimmed();
        if (indexed.fnsku.isEmpty() && !unmatched.contains(fnsku)) unmatched.append(fnsku);
        QDateTime scannedAt = QDateTime::fromString(
            cells.value(timeCol).trimmed(), QStringLiteral("yyyy/M/d HH:mm:ss"));
        if (!scannedAt.isValid())
            scannedAt = QDateTime::fromString(cells.value(timeCol).trimmed(), "yyyy/M/d");
        if (!scannedAt.isValid()) scannedAt = QDateTime::fromString(cells.value(timeCol).trimmed(), Qt::ISODate);
        if (!scannedAt.isValid()) scannedAt = QDateTime::currentDateTime();
        for (int b = 0; b < boxNumbers.size(); ++b) {
            const QString box = boxNumbers.at(b).trimmed();
            if (!loadedBoxes.contains(box)) loadedBoxes.append(box);
            const int groupNumber = rowGroupNumbers.value(b);
            const int groupSlot = rowGroupSlots.value(b);
            if (rowWarehouse) {
                WarehouseGroup &group = loadedWarehouseGroups[groupNumber];
                group.number = groupNumber;
                while (group.boxIds.size() < 5) group.boxIds.append(QString());
                group.boxIds[groupSlot - 1] = box;
            }
            for (int i = 0; i < counts.at(b); ++i) {
                ScanRecord record{fnsku, sku, indexed.title, box, scannedAt};
                record.packingMode = rowWarehouse
                    ? static_cast<int>(PackingMode::Warehouse) : static_cast<int>(PackingMode::Loose);
                record.warehouseGroup = groupNumber;
                record.warehouseSlot = groupSlot;
                loadedRecords.append(record);
            }
        }
        bool totalOk = false;
        const int declaredTotal = cells.value(totalCol).toInt(&totalOk);
        if (totalCol >= 0 && totalOk && declaredTotal != packedTotal)
            inconsistentRows.append(QString::number(r + 1));
    }
    if (loadedRecords.isEmpty() && loadedPlan.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("加载失败"),
            QStringLiteral("文件中没有可加载的有效装箱记录或装箱计划，当前数据未作修改。"));
        return;
    }
    if (warehouseFile && !loadedRecords.isEmpty()) {
        QStringList boxesWithoutGroup;
        for (const ScanRecord &record : std::as_const(loadedRecords)) {
            if (record.warehouseGroup <= 0 || record.warehouseSlot < 1 || record.warehouseSlot > 5) {
                if (!boxesWithoutGroup.contains(record.box))
                    boxesWithoutGroup.append(record.box);
            }
        }
        if (!boxesWithoutGroup.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("分仓装箱单不完整"),
                QStringLiteral("以下箱号缺少有效的“分仓组信息”，无法恢复五箱校验关系：\n%1\n\n当前数据未作修改。")
                    .arg(boxesWithoutGroup.join(QStringLiteral("、"))));
            return;
        }
    }

    QVector<PackingPlanItem> nextPlan = packingPlan;
    if (planCol >= 0)
        nextPlan = loadedPlan;
    QVector<WarehouseGroup> nextWarehouseGroups;
    const auto loadedCountsForBox = [&loadedRecords](const QString &box) {
        QHash<QString, int> result;
        for (const ScanRecord &record : loadedRecords) {
            if (record.box == box)
                ++result[record.fnsku.trimmed().toUpper()];
        }
        return result;
    };
    if (warehouseFile) {
        for (ScanRecord &record : loadedRecords)
            record.packingMode = static_cast<int>(PackingMode::Warehouse);
        QStringList invalidGroups;
        for (WarehouseGroup group : loadedWarehouseGroups) {
            QSet<QString> uniqueBoxes;
            bool validGroup = group.boxIds.size() == 5;
            for (const QString &boxValue : std::as_const(group.boxIds)) {
                const QString box = boxValue.trimmed();
                if (box.isEmpty() || uniqueBoxes.contains(box)) {
                    validGroup = false;
                    break;
                }
                uniqueBoxes.insert(box);
            }
            if (!validGroup) {
                invalidGroups.append(QString::number(group.number));
                continue;
            }

            const QHash<QString, int> firstCounts = loadedCountsForBox(group.boxIds.first());
            bool fiveBoxesBalanced = !firstCounts.isEmpty();
            for (int slot = 1; slot < group.boxIds.size(); ++slot)
                fiveBoxesBalanced = fiveBoxesBalanced
                    && loadedCountsForBox(group.boxIds.at(slot)) == firstCounts;
            int sealCount = 0;
            for (const QString &box : group.boxIds)
                sealCount += loadedSeals.contains(box) ? 1 : 0;
            if (sealCount > 0 && (sealCount != 5 || !fiveBoxesBalanced)) {
                QMessageBox::warning(this, QStringLiteral("分仓封箱信息错误"),
                    QStringLiteral("第 %1 组必须同时具有完整的5箱重量与箱规，且五箱商品数量一致。\n当前装箱数据未作修改。")
                        .arg(group.number));
                return;
            }
            group.completed = fiveBoxesBalanced;
            nextWarehouseGroups.append(group);
        }
        if (!invalidGroups.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("分仓装箱单不完整"),
                QStringLiteral("以下分仓组没有完整且唯一的1—5号箱位：%1\n\n当前数据未作修改。")
                    .arg(invalidGroups.join(QStringLiteral("、"))));
            return;
        }
    }

    sealedBoxes = std::move(loadedSeals);
    reopenedBoxes.clear();
    sealEditingBox.clear();
    ui->sealWeightInput->setValue(0);
    ui->sealSizeCombo->setCurrentIndex(-1);
    records = std::move(loadedRecords);
    boxes = std::move(loadedBoxes);
    packingPlan = std::move(nextPlan);
    warehouseGroups = std::move(nextWarehouseGroups);
    expandedWarehouseGroups.clear();
    collapsedWarehouseGroups.clear();
    packingMode = warehouseFile ? PackingMode::Warehouse : PackingMode::Loose;
    currentBoxIndex = boxes.isEmpty() ? -1 : 0;
    ui->label_6->clear();
    ui->label_wh_current->clear();
    {
        QSignalBlocker looseScanBlocker(ui->textEdit);
        QSignalBlocker warehouseScanBlocker(ui->textEdit_wh_scan);
        ui->textEdit->clear();
        ui->textEdit_wh_scan->clear();
    }
    ui->textEdit_2->clear();
    ui->textEdit_wh_box->clear();
    rebuildHistory();
    rebuildPackingPlan();
    if (!boxes.isEmpty() && packingMode == PackingMode::Loose) {
        activeBoxDisplay()->setPlainText(boxes.first());
        activeBoxDisplay()->setAlignment(Qt::AlignCenter);
    }
    updateModeUi();
    saveSessionState();
    QString result = QStringLiteral("已加载 %1 条扫码记录，%2 个箱号。")
        .arg(records.size()).arg(boxes.size());
    if (!unmatched.isEmpty()) result += QStringLiteral("\n索引表未找到 %1 个 FNSKU：%2")
        .arg(unmatched.size()).arg(unmatched.mid(0, 10).join(QStringLiteral("、")));
    if (!invalidRows.isEmpty()) result += QStringLiteral("\n装箱数量与箱号不对应，已跳过行：%1")
        .arg(invalidRows.join(QStringLiteral("、")));
    if (!inconsistentRows.isEmpty()) result += QStringLiteral("\n总数量与装箱数量合计不一致的行：%1")
        .arg(inconsistentRows.join(QStringLiteral("、")));
    QMessageBox::information(this, QStringLiteral("加载完成"), result);
    focusPackingInput();
}

void MainWindow::loadPackingListLegacy()
{
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("加载装箱单"), QString(),
        QStringLiteral("Excel 工作簿 (*.xlsx)"));
    if (path.isEmpty())
        return;
    QZipReader zip(path);
    const QByteArray xml = zip.fileData("xl/worksheets/sheet1.xml");
    if (xml.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("加载失败"), QStringLiteral("无法读取该装箱单。"));
        return;
    }

    clearRecords();
    QXmlStreamReader reader(xml);
    QStringList cells;
    QStringList headers;
    QString cellText;
    bool firstRow = true;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.isStartElement() && (reader.name() == QLatin1String("t") || reader.name() == QLatin1String("v")))
            cellText = reader.readElementText();
        else if (reader.isEndElement() && reader.name() == QLatin1String("c")) {
            cells.append(cellText);
            cellText.clear();
        } else if (reader.isEndElement() && reader.name() == QLatin1String("row")) {
            if (firstRow) {
                firstRow = false;
                headers = cells;
            } else if (cells.size() >= 3) {
                if (headers.value(0) == QStringLiteral("SKU")) {
                    const QString sku = cells.value(0);
                    const QString fnsku = cells.value(1);
                    const QStringList packedCounts = cells.value(3).simplified().split(' ', Qt::SkipEmptyParts);
                    const QStringList boxNumbers = cells.value(4).simplified().split(' ', Qt::SkipEmptyParts);
                    QDateTime scannedAt = QDateTime::fromString(cells.value(5), "yyyy/M/d");
                    if (!scannedAt.isValid()) scannedAt = QDateTime::currentDateTime();
                    const QString title = productIndex.value(fnsku).title;
                    for (int b = 0; b < boxNumbers.size(); ++b) {
                        const QString box = boxNumbers.at(b);
                        const int count = qMax(1, packedCounts.value(b).toInt());
                        if (!boxes.contains(box)) boxes.append(box);
                        for (int i = 0; i < count; ++i)
                            records.append({fnsku, sku, title, box, scannedAt});
                    }
                } else {
                    const QString box = cells.at(0);
                    const QString fnsku = cells.at(1);
                    const int count = qMax(1, cells.at(2).toInt());
                    if (!boxes.contains(box)) boxes.append(box);
                    QDateTime scannedAt = QDateTime::fromString(cells.value(3), "yyyy-MM-dd HH:mm:ss");
                    if (!scannedAt.isValid()) scannedAt = QDateTime::currentDateTime();
                    for (int i = 0; i < count; ++i)
                        records.append({fnsku, QString(), QString(), box, scannedAt});
                }
            }
            cells.clear();
        }
    }
    if (reader.hasError()) {
        clearRecords();
        QMessageBox::critical(this, QStringLiteral("加载失败"), QStringLiteral("装箱单格式不正确。"));
        return;
    }
    rebuildHistory();
    rebuildPackingPlan();
    // Synchronize the current box with the boxes restored from the packing list.
    if (!boxes.isEmpty()) {
        currentBoxIndex = 0;
        activeBoxDisplay()->setPlainText(boxes.first());
        activeBoxDisplay()->setAlignment(Qt::AlignCenter);
    }
    saveSessionState();
    QMessageBox::information(this, QStringLiteral("加载完成"),
        QStringLiteral("已加载 %1 条扫码记录、%2 个箱号。")
            .arg(records.size()).arg(boxes.size()));
    focusPackingInput();
}

bool MainWindow::configureLingxingIndex()
{
    const LingxingIndexSettings current = lingxingIndexSettings();
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("领星配置"));
    dialog.resize(660, 0);

    auto *layout = new QVBoxLayout(&dialog);
    auto *help = new QLabel(QStringLiteral("复用刷仓库保存的领星网页登录账号。索引更新会用 Chrome 或 Edge 登录，网页要求验证时请在浏览器完成。"));
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *form = new QFormLayout;
    layout->addLayout(form);
    const auto pathField = [&](const QString &label, const QString &value, const QString &filter,
                               const QString &name) {
        auto *row = new QWidget;
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        auto *edit = new QLineEdit(QDir::toNativeSeparators(value));
        edit->setObjectName(name);
        auto *browse = new QPushButton(QStringLiteral("浏览…"));
        line->addWidget(edit, 1);
        line->addWidget(browse);
        form->addRow(label, row);
        connect(browse, &QPushButton::clicked, &dialog, [edit, &dialog, label, filter] {
            const QString file = QFileDialog::getOpenFileName(&dialog, label, edit->text(), filter);
            if (!file.isEmpty())
                edit->setText(QDir::toNativeSeparators(file));
        });
        return edit;
    };
    auto *config = pathField(QStringLiteral("领星账号配置"), current.config,
                             QStringLiteral("YAML 配置 (*.yaml *.yml)"), QStringLiteral("lingxingConfigFile"));
    auto *python = pathField(QStringLiteral("Python 程序"), current.python,
                             QStringLiteral("Python 程序 (*.exe)"), QStringLiteral("lingxingPythonProgram"));

    auto *status = new QLabel;
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(QStringLiteral("保存"));
    buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        const QString configFile = QDir::fromNativeSeparators(config->text().trimmed());
        const QString pythonProgram = QDir::fromNativeSeparators(python->text().trimmed());
        if (!QFileInfo(configFile).isFile()) {
            status->setText(QStringLiteral("请选择含已保存领星网页账号的 config.yaml。"));
            return;
        }
        if (!QFileInfo(pythonProgram).isFile()) {
            status->setText(QStringLiteral("请选择自带 Playwright 的刷仓库内置 Python，或选择已安装 Playwright 的 Python。"));
            return;
        }
        QSettings settings(QStringLiteral("ScanAndPack"), QStringLiteral("ScanAndPack"));
        settings.setValue(QStringLiteral("lingxing/config"), QFileInfo(configFile).absoluteFilePath());
        settings.setValue(QStringLiteral("lingxing/python"), QFileInfo(pythonProgram).absoluteFilePath());
        dialog.accept();
    });
    layout->addWidget(buttons);
    return dialog.exec() == QDialog::Accepted;
}

void MainWindow::on_pushButton_8_clicked()
{
    if (indexProcess)
        return;
    LingxingIndexSettings settings = lingxingIndexSettings();
    if (!settings.ready()) {
        if (!configureLingxingIndex())
            return;
        settings = lingxingIndexSettings();
        if (!settings.ready())
            return;
    }

    const QString worker = indexWorkerDirectory.filePath(QStringLiteral("inventory.py"));
    if (!indexWorkerDirectory.isValid()
        || (!QFileInfo::exists(worker) && !QFile::copy(QStringLiteral(":/lingxing/inventory.py"), worker))) {
        QMessageBox::warning(this, QStringLiteral("更新失败"), QStringLiteral("无法准备领星网页登录程序。"));
        return;
    }

    auto *process = new QProcess(this);
    indexProcess = process;
    indexProgressBuffer.clear();
    setIndexSyncUi(true, QStringLiteral("正在更新索引…"));
    ui->statusbar->showMessage(QStringLiteral("正在打开领星网页登录。"));
    connect(process, &QProcess::readyReadStandardError, this, [this, process] {
        static const QByteArray prefix("INDEX_STATUS ");
        indexProgressBuffer.append(process->readAllStandardError());
        qsizetype end;
        while ((end = indexProgressBuffer.indexOf('\n')) >= 0) {
            const QByteArray line = indexProgressBuffer.first(end);
            indexProgressBuffer.remove(0, end + 1);
            if (line.startsWith(prefix))
                ui->statusbar->showMessage(QString::fromUtf8(line.sliced(prefix.size()).trimmed()));
        }
    });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finishWebIndex(QStringLiteral("无法启动 Python，请检查领星配置里的程序路径。"));
    });
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus exitStatus) {
        const QJsonObject result = QJsonDocument::fromJson(process->readAllStandardOutput()).object();
        const QJsonValue rows = result.value(QStringLiteral("rows"));
        QString summary;
        QString error;
        if (exitStatus == QProcess::NormalExit && code == 0 && result.value(QStringLiteral("ok")).toBool() && rows.isArray()) {
            error = applyWebIndex(rows.toArray(), summary);
        } else {
            error = result.value(QStringLiteral("error")).toString();
            if (error.isEmpty())
                error = QStringLiteral("没有读到可用的领星索引，请检查 Python 和网页登录后重试。");
        }
        finishWebIndex(error);
        if (error.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("更新完成"), summary);
            focusPackingInput();
        }
    });
    process->setWorkingDirectory(indexWorkerDirectory.path());
    process->start(settings.python, {
        QStringLiteral("-B"), QStringLiteral("-u"), QStringLiteral("-X"), QStringLiteral("utf8"),
        worker, QStringLiteral("--config"), settings.config
    });
}

void MainWindow::finishWebIndex(const QString &error)
{
    indexProcess->disconnect(this);
    indexProcess->deleteLater();
    indexProcess = nullptr;
    setIndexSyncUi(false);
    ui->statusbar->clearMessage();
    if (!error.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("更新失败"), error);
        focusPackingInput();
    }
}

QString MainWindow::applyWebIndex(const QJsonArray &rows, QString &summary)
{
    const QString path = QDir(dataDirectory()).filePath(QStringLiteral("fnsku_sku_index.xlsx"));
    QLockFile lock(path + QStringLiteral(".lock"));
    if (!lock.tryLock())
        return QStringLiteral("索引正在由另一个扫码装箱窗口更新，请稍后重试。");

    const bool indexExists = QFileInfo::exists(path);
    QHash<QString, ProductIndexRecord> updated;
    if (indexExists) {
        const QString readError = readProductIndexXlsx(path, updated);
        if (!readError.isEmpty())
            return readError;
    }

    const auto disagrees = [](const QString &first, const QString &second) {
        return !first.isEmpty() && !second.isEmpty() && first != second;
    };
    const auto mappingDiffers = [&](const ProductIndexRecord &first, const ProductIndexRecord &second) {
        return disagrees(first.msku, second.msku) || disagrees(first.asin, second.asin)
            || disagrees(first.sku, second.sku);
    };
    QHash<QString, ProductIndexRecord> incoming;
    QSet<QString> conflicts;
    QHash<QString, QSet<QString>> aliasCodes;
    const auto addAliases = [&](const ProductIndexRecord &record) {
        for (const QString &alias : {record.sku, record.msku}) {
            if (!alias.isEmpty())
                aliasCodes[alias.toUpper()].insert(record.fnsku);
        }
    };
    for (const auto &record : std::as_const(updated))
        addAliases(record);

    int invalid = 0;
    static const QRegularExpression fnskuPattern(QStringLiteral("^[A-Z0-9]{10}$"));
    for (const QJsonValue &value : rows) {
        const QJsonObject object = value.toObject();
        const auto field = [&](const char *name) { return object.value(QLatin1String(name)).toString().trimmed(); };
        ProductIndexRecord record{field("fnsku").toUpper(), field("sku"), field("seller_sku"), field("asin"),
                                 field("title"), field("seller"), field("image_url")};
        if (!fnskuPattern.match(record.fnsku).hasMatch() || record.msku.isEmpty() || record.asin.isEmpty()) {
            ++invalid;
            continue;
        }
        auto previous = incoming.find(record.fnsku);
        if (previous != incoming.end()) {
            if (mappingDiffers(previous.value(), record))
                conflicts.insert(record.fnsku);
            if (previous->sku.isEmpty()) previous->sku = record.sku;
            if (previous->title.isEmpty()) previous->title = record.title;
            if (previous->seller.isEmpty()) previous->seller = record.seller;
            if (previous->imageUrl.isEmpty()) previous->imageUrl = record.imageUrl;
        } else {
            incoming.insert(record.fnsku, record);
        }
        addAliases(record);
    }
    if (incoming.isEmpty())
        return QStringLiteral("领星未返回可用于扫码的 FNSKU、MSKU 与 ASIN。");

    int added = 0;
    int changed = 0;
    for (auto record : std::as_const(incoming)) {
        if (conflicts.contains(record.fnsku))
            continue;
        auto existing = updated.find(record.fnsku);
        const auto ownsAlias = [&](const QString &alias) { return aliasCodes.value(alias.toUpper()).size() <= 1; };
        if (existing == updated.end()) {
            if (!ownsAlias(record.sku) || !ownsAlias(record.msku)) {
                conflicts.insert(record.fnsku);
                continue;
            }
            if (record.sku.isEmpty()) record.sku = record.msku;
            updated.insert(record.fnsku, record);
            ++added;
            continue;
        }
        ProductIndexRecord previous = existing.value();
        if (previous.sku == previous.msku && record.msku == previous.msku && ownsAlias(record.sku))
            previous.sku.clear(); // Older refreshes stored the MSKU as the local SKU when it was missing.
        if (mappingDiffers(previous, record)
            || (previous.sku.isEmpty() && !ownsAlias(record.sku))
            || (previous.msku.isEmpty() && !ownsAlias(record.msku))) {
            conflicts.insert(record.fnsku);
            continue;
        }
        if (record.sku.isEmpty()) record.sku = existing->sku.isEmpty() ? record.msku : existing->sku;
        if (record.title.isEmpty()) record.title = existing->title;
        if (record.seller.isEmpty()) record.seller = existing->seller;
        if (record.imageUrl.isEmpty()) record.imageUrl = existing->imageUrl;
        if (record.sku != existing->sku || record.msku != existing->msku || record.asin != existing->asin
            || record.title != existing->title || record.seller != existing->seller || record.imageUrl != existing->imageUrl) {
            existing.value() = record;
            ++changed;
        }
    }

    QString backup;
    if (added || changed) {
        if (indexExists) {
            const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz"));
            backup = QDir(dataDirectory()).filePath(QStringLiteral("fnsku_sku_index-更新前-%1.xlsx").arg(stamp));
            if (!QFile::copy(path, backup))
                return QStringLiteral("无法备份扫码索引表，请关闭正在使用索引表的程序后重试。");
        }
        if (!writeProductIndexXlsx(path, updated))
            return QStringLiteral("无法保存索引表，请关闭 Excel 或 WPS 并检查目录写入权限。");
    }

    productIndex.swap(updated);
    updateIndexUi(productIndex.size());
    rebuildHistory();
    rebuildPackingPlan();
    summary = QStringLiteral("新增 %1 条，更新 %2 条。当前有效索引 %3 条。").arg(added).arg(changed).arg(productIndex.size());
    if (!conflicts.isEmpty())
        summary += QStringLiteral("\n跳过 %1 个有冲突的 FNSKU。已有映射已保留。").arg(conflicts.size());
    if (invalid)
        summary += QStringLiteral("\n跳过 %1 条缺少有效标识的记录。").arg(invalid);
    if (!backup.isEmpty())
        summary += QStringLiteral("\n原表备份位于 %1。").arg(QDir::toNativeSeparators(backup));
    return {};
}

bool MainWindow::writeProductIndexXlsx(const QString &path, const QHash<QString, ProductIndexRecord> &index) const
{
    QString sheet = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
                    "<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>";
    auto addRow = [&sheet](int rowNumber, const QStringList &values) {
        sheet += QString("<row r=\"%1\">").arg(rowNumber);
        for (int i = 0; i < values.size(); ++i)
            sheet += QString("<c r=\"%1%2\" t=\"inlineStr\"><is><t>%3</t></is></c>")
                .arg(QChar('A' + i)).arg(rowNumber).arg(xmlEscape(values.at(i)));
        sheet += "</row>";
    };
    addRow(1, {"FNSKU", "SKU", "MSKU", "ASIN", QStringLiteral("商品标题"),
               QStringLiteral("店铺"), QStringLiteral("图片")});
    int rowNumber = 2;
    QStringList codes = index.keys();
    codes.sort();
    for (const QString &code : codes) {
        const auto &record = index.constFind(code).value();
        addRow(rowNumber++, {record.fnsku, record.sku, record.msku, record.asin,
                             record.title, record.seller, record.imageUrl});
    }
    sheet += "</sheetData></worksheet>";
    QByteArray workbook;
    QBuffer buffer(&workbook);
    if (!buffer.open(QIODevice::WriteOnly)) return false;
    QZipWriter zip(&buffer);
    zip.setCompressionPolicy(QZipWriter::AutoCompress);
    zip.addFile("[Content_Types].xml", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\"><Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/><Default Extension=\"xml\" ContentType=\"application/xml\"/><Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/><Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/></Types>"));
    zip.addFile("_rels/.rels", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/></Relationships>"));
    zip.addFile("xl/workbook.xml", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\"><sheets><sheet name=\"FNSKU索引\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>"));
    zip.addFile("xl/_rels/workbook.xml.rels", QByteArray("<?xml version=\"1.0\" encoding=\"UTF-8\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\"><Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/></Relationships>"));
    zip.addFile("xl/worksheets/sheet1.xml", sheet.toUtf8());
    zip.close();
    if (zip.status() != QZipWriter::NoError) return false;
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(workbook) == workbook.size() && file.commit();
}

void MainWindow::loadProductIndexXlsx()
{
    const QString path = QDir(dataDirectory()).filePath(QStringLiteral("fnsku_sku_index.xlsx"));
    if (!QFileInfo::exists(path)) {
        writeProductIndexXlsx(path, productIndex);
        return;
    }
    readProductIndexXlsx(path, productIndex);
}

QString MainWindow::readProductIndexXlsx(const QString &path, QHash<QString, ProductIndexRecord> &index) const
{
    QString error;
    const QVector<QStringList> rows = readSimpleXlsx(path, &error);
    if (!error.isEmpty())
        return QStringLiteral("无法读取当前扫码索引表，请检查文件是否可在 Excel 或 WPS 中打开。");
    const QStringList header = rows.value(0);
    if (header.value(0) != QStringLiteral("FNSKU") || header.value(1) != QStringLiteral("SKU")
        || header.value(2) != QStringLiteral("MSKU") || header.value(3) != QStringLiteral("ASIN")) {
        return QStringLiteral("当前文件的表头须包含 FNSKU、SKU、MSKU 和 ASIN，请检查扫码索引表。");
    }
    for (qsizetype i = 1; i < rows.size(); ++i) {
        const auto &cells = rows.at(i);
        if (!cells.value(0).isEmpty()) {
            ProductIndexRecord record{cells.value(0).toUpper(), cells.value(1), cells.value(2), cells.value(3),
                                      cells.value(4), cells.value(5), cells.value(6)};
            index.insert(record.fnsku, record);
        }
    }
    return {};
}

void MainWindow::on_pushButton_9_clicked()
{
    const QString path = QDir(dataDirectory()).filePath("fnsku_sku_index.xlsx");
    if (!QFileInfo::exists(path)) {
        QMessageBox::information(this, QStringLiteral("提示"),
            QStringLiteral("索引表尚未生成，请先点击“更新索引表”。"));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}
