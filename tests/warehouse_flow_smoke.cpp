#include <QApplication>
#include <QAbstractButton>
#include <QDir>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QPixmap>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>
#include <cstdio>
#include <cmath>

#include "../mainwindow.h"

namespace {
int fail(const QString &message)
{
    qCritical().noquote() << message;
    const QByteArray utf8 = message.toUtf8();
    std::fprintf(stderr, "%s\n", utf8.constData());
    std::fflush(stderr);
    return 1;
}

bool writePartiallySealedWorkbook(const QString &source, const QString &destination)
{
    QZipReader input(source);
    QZipWriter output(destination);
    output.setCompressionPolicy(QZipWriter::AutoCompress);
    bool changedSheet = false;
    for (const auto &entry : input.fileInfoList()) {
        if (!entry.isFile) continue;
        QByteArray data = input.fileData(entry.filePath);
        if (entry.filePath == QLatin1String("xl/worksheets/sheet1.xml")) {
            const QString sheet = QString::fromUtf8(data);
            const QRegularExpression cellPattern(QStringLiteral(
                "<c r=\"([FKLMN])([0-9]+)\"[^>]*><is><t>([^<]*)</t></is></c>"));
            QHash<int, int> boxIndexForRow;
            auto cells = cellPattern.globalMatch(sheet);
            while (cells.hasNext()) {
                const auto cell = cells.next();
                if (cell.captured(1) != QLatin1String("F") || cell.captured(2).toInt() <= 1) continue;
                const auto boxes = cell.captured(3).split(QLatin1Char(' '), Qt::SkipEmptyParts);
                const int boxIndex = boxes.indexOf(QStringLiteral("BX5"));
                if (boxIndex >= 0) boxIndexForRow.insert(cell.captured(2).toInt(), boxIndex);
            }
            if (boxIndexForRow.isEmpty()) return false;
            QString modified;
            qsizetype copied = 0;
            int changedCells = 0;
            cells = cellPattern.globalMatch(sheet);
            while (cells.hasNext()) {
                const auto match = cells.next();
                modified += sheet.mid(copied, match.capturedStart() - copied);
                QString cell = match.captured();
                const int row = match.captured(2).toInt();
                const QString column = match.captured(1);
                if (column != QLatin1String("F") && boxIndexForRow.contains(row)) {
                    auto tokens = match.captured(3).split(QLatin1Char(' '), Qt::SkipEmptyParts);
                    const int index = boxIndexForRow.value(row);
                    if (tokens.size() != 5 || index >= tokens.size()) return false;
                    tokens[index] = column == QLatin1String("M") ? QStringLiteral("未封箱") : QStringLiteral("-");
                    cell.replace(match.capturedStart(3) - match.capturedStart(), match.capturedLength(3),
                                 tokens.join(QLatin1Char(' ')));
                    ++changedCells;
                }
                modified += cell;
                copied = match.capturedEnd();
            }
            modified += sheet.mid(copied);
            if (changedCells != boxIndexForRow.size() * 4) return false;
            data = modified.toUtf8();
            changedSheet = true;
        }
        output.addFile(entry.filePath, data);
    }
    output.close();
    return changedSheet && output.status() == QZipWriter::NoError;
}
}

int main(int argc, char *argv[])
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication application(argc, argv);
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyh.ttc"));
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyhbd.ttc"));
    application.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    MainWindow window;
    window.resize(qEnvironmentVariableIntValue("WAREHOUSE_TEST_WIDTH") > 0
                      ? qEnvironmentVariableIntValue("WAREHOUSE_TEST_WIDTH") : 1400,
                  qEnvironmentVariableIntValue("WAREHOUSE_TEST_HEIGHT") > 0
                      ? qEnvironmentVariableIntValue("WAREHOUSE_TEST_HEIGHT") : 850);
    window.show();
    application.processEvents();

    auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("tabWidget"));
    auto *boxInput = window.findChild<QLineEdit *>(QStringLiteral("lineEdit_wh_box"));
    auto *createBoxes = window.findChild<QPushButton *>(QStringLiteral("pushButton_wh_create"));
    auto *scanInput = window.findChild<QTextEdit *>(QStringLiteral("textEdit_wh_scan"));
    auto *destination = window.findChild<QLabel *>(QStringLiteral("label_wh_current"));
    auto *boxMap = window.findChild<QTextEdit *>(QStringLiteral("textEdit_wh_box"));
    auto *completeGroup = window.findChild<QPushButton *>(QStringLiteral("completeBoxButton"));
    auto *clearData = window.findChild<QPushButton *>(QStringLiteral("pushButton_wh_clear_data"));
    if (!tabs || !boxInput || !createBoxes || !scanInput || !destination || !boxMap
        || !completeGroup || !clearData)
        return fail(QStringLiteral("分仓页面控件不完整"));
    const QString autosavePath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                     .filePath(QStringLiteral("扫码入库/packing_autosave.json"));
    const auto savedState = [&] {
        QFile saved(autosavePath);
        if (!saved.open(QIODevice::ReadOnly)) qFatal("Cannot read isolated warehouse autosave");
        return QJsonDocument::fromJson(saved.readAll()).object();
    };

    tabs->setCurrentIndex(1);
    application.processEvents();
    // Cancellation must not create a partial group.
    QTimer::singleShot(0, [] {
        if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
            dialog->reject();
    });
    createBoxes->click();
    if (!window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard")).isEmpty())
        return fail(QStringLiteral("取消创建仍然生成了分仓组"));

    bool validationPassed = false;
    QTimer::singleShot(0, [&] {
        auto *dialog = QApplication::activeModalWidget();
        if (!dialog) return;
        auto *bulk = dialog->findChild<QLineEdit *>(QStringLiteral("groupBoxBulkInput"));
        auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("confirmCreateGroupButton"));
        auto *error = dialog->findChild<QLabel *>(QStringLiteral("groupCreateError"));
        if (!bulk || !confirm || !error) return;
        auto *first = dialog->findChild<QLineEdit *>(QStringLiteral("groupBoxInput1"));
        first->setFocus();
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(first, &enter);
        const bool scanEnterKeepsDialog = dialog->isVisible();
        dialog->grab().save(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
            .filePath(QStringLiteral("warehouse_create_group.png")));
        bulk->setText(QStringLiteral("BX1 BX1 BX3 BX4 BX5"));
        confirm->click();
        const bool duplicateRejected = !error->text().isEmpty() && dialog->isVisible();
        bulk->setText(QStringLiteral("BX1 BX2 BX3"));
        confirm->click();
        const bool partialRejected = !error->text().isEmpty() && dialog->isVisible();
        bulk->setText(QStringLiteral("BX1 BX2 BX3 BX4 BX5"));
        validationPassed = duplicateRejected && partialRejected && scanEnterKeepsDialog;
        confirm->click();
    });
    createBoxes->click();
    if (!validationPassed)
        return fail(QStringLiteral("箱号重复或少于五箱时没有拒绝创建"));
    const auto initialCards = window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"));
    if (initialCards.size() != 1
        || initialCards.first()->findChildren<QWidget *>(QStringLiteral("boxCard")).size() != 5)
        return fail(QStringLiteral("创建后左侧没有完整展示一组五个空箱"));
    if (createBoxes->isEnabled())
        return fail(QStringLiteral("当前组未完成时仍可创建下一组"));
    application.processEvents();

    for (int slot = 1; slot <= 5; ++slot) {
        scanInput->setPlainText(QStringLiteral("X123456789"));
        application.processEvents();
        if (!destination->text().contains(QStringLiteral("放入 %1 号位").arg(slot)))
            return fail(QStringLiteral("同款首轮未分配到 %1 号位：%2")
                .arg(slot).arg(destination->text()));
    }

    // The sixth and seventh identical items start the next 1->5 round.
    scanInput->setPlainText(QStringLiteral("X123456789"));
    application.processEvents();
    if (!destination->text().contains(QStringLiteral("放入 1 号位")))
        return fail(QStringLiteral("同款第二轮没有回到1号位"));
    scanInput->setPlainText(QStringLiteral("X123456789"));
    application.processEvents();
    if (!destination->text().contains(QStringLiteral("放入 2 号位")))
        return fail(QStringLiteral("同款第二轮没有进入2号位"));

    // A different FNSKU owns an independent five-box rotation.
    scanInput->setPlainText(QStringLiteral("Y123456789"));
    application.processEvents();
    if (!destination->text().contains(QStringLiteral("放入 1 号位")))
        return fail(QStringLiteral("新款没有从1号位开始"));

    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    completeGroup->click();
    if (!completeGroup->isEnabled() || createBoxes->isEnabled())
        return fail(QStringLiteral("五箱数量不一致时仍然完成了分组"));

    // Returning to the first FNSKU must fill its current minimum (slot 3).
    scanInput->setPlainText(QStringLiteral("X123456789"));
    application.processEvents();
    if (!destination->text().contains(QStringLiteral("放入 3 号位")))
        return fail(QStringLiteral("原款没有继续补到3号位"));

    // Undo one X item from slot 2. The next X scan must repair slot 2,
    // proving the route is derived from real per-box counts, not a global cursor.
    QPushButton *slotTwoUndo = nullptr;
    for (QPushButton *button : window.findChildren<QPushButton *>()) {
        if (button->objectName() != QStringLiteral("removeButton"))
            continue;
        QWidget *boxCard = button->parentWidget() ? button->parentWidget()->parentWidget() : nullptr;
        QLabel *boxTitle = boxCard
            ? boxCard->findChild<QLabel *>(QStringLiteral("boxTitle"), Qt::FindDirectChildrenOnly)
            : nullptr;
        if (boxTitle && boxTitle->text().contains(QStringLiteral("2号位"))) {
            slotTwoUndo = button;
            break;
        }
    }
    if (!slotTwoUndo)
        return fail(QStringLiteral("没有找到2号位的撤销按钮"));
    slotTwoUndo->click();
    application.processEvents();
    scanInput->setPlainText(QStringLiteral("X123456789"));
    application.processEvents();
    if (!destination->text().contains(QStringLiteral("放入 2 号位")))
        return fail(QStringLiteral("撤销后没有自动补回2号位"));

    for (int slot = 1; slot <= 5; ++slot) {
        if (!boxMap->toPlainText().contains(QStringLiteral("%1号位  BX%1").arg(slot)))
            return fail(QStringLiteral("箱位映射缺少 %1 号位").arg(slot));
    }

    const QString screenshotPath = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
                                       .filePath(QStringLiteral("warehouse_flow_smoke.png"));
    if (!window.grab().save(screenshotPath))
        return fail(QStringLiteral("无法保存界面验证截图"));

    // Finish the two per-SKU rounds so every box has the same SKU/count map.
    for (int slot = 4; slot <= 5; ++slot) {
        scanInput->setPlainText(QStringLiteral("X123456789"));
        application.processEvents();
        if (!destination->text().contains(QStringLiteral("放入 %1 号位").arg(slot)))
            return fail(QStringLiteral("X款收尾未进入 %1 号位").arg(slot));
    }
    for (int slot = 2; slot <= 5; ++slot) {
        scanInput->setPlainText(QStringLiteral("Y123456789"));
        application.processEvents();
        if (!destination->text().contains(QStringLiteral("放入 %1 号位").arg(slot)))
            return fail(QStringLiteral("Y款收尾未进入 %1 号位").arg(slot));
    }

    // A balanced group stays open until all five physical boxes have seal data.
    const QJsonObject beforeSealing = savedState();
    bool sealCancelled = false;
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != QStringLiteral("warehouseSealDialog"))
            qFatal("Balanced group did not open the five-box sealing dialog");
        auto *weight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight1"));
        auto *size = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize1"));
        auto *cancel = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealCancel"));
        if (!weight || !size || !cancel) qFatal("Five-box sealing controls are missing");
        weight->setValue(19.6); size->setCurrentIndex(0);
        sealCancelled = true;
        cancel->click();
    });
    completeGroup->click();
    application.processEvents();
    if (!sealCancelled || !completeGroup->isEnabled() || createBoxes->isEnabled()
        || savedState().value(QStringLiteral("warehouseGroups")) != beforeSealing.value(QStringLiteral("warehouseGroups"))
        || !savedState().value(QStringLiteral("sealedBoxes")).toObject().isEmpty())
        return fail(QStringLiteral("取消五箱称重后仍锁定分组或保存了部分封箱信息"));

    // Atomic-save failure must not leave an in-memory completion or seal lock.
    bool failedSaveRejected = false;
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != QStringLiteral("warehouseSealDialog"))
            qFatal("Could not reopen sealing after cancelling");
        auto *weight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight1"));
        auto *size = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize1"));
        auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealConfirm"));
        auto *cancel = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealCancel"));
        auto *error = dialog->findChild<QLabel *>(QStringLiteral("warehouseSealError"));
        if (!weight || !size || !confirm || !cancel || !error) qFatal("Sealing controls are missing");
        weight->setValue(19.6); size->setCurrentIndex(0);
        const QString backup = autosavePath + QStringLiteral(".before-seal");
        if (!QFile::rename(autosavePath, backup) || !QDir().mkdir(autosavePath))
            qFatal("Cannot create isolated save-failure fixture");
        confirm->click();
        failedSaveRejected = dialog->isVisible() && !error->text().isEmpty();
        if (!QDir().rmdir(autosavePath) || !QFile::rename(backup, autosavePath))
            qFatal("Cannot restore isolated save-failure fixture");
        cancel->click();
    });
    completeGroup->click();
    application.processEvents();
    if (!failedSaveRejected || !completeGroup->isEnabled() || createBoxes->isEnabled()
        || savedState().value(QStringLiteral("warehouseGroups")) != beforeSealing.value(QStringLiteral("warehouseGroups"))
        || !savedState().value(QStringLiteral("sealedBoxes")).toObject().isEmpty())
        return fail(QStringLiteral("保存失败后五箱封箱信息没有完整回滚"));

    bool sealingValidationPassed = false;
    QTimer::singleShot(0, [&] {
        auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        if (!dialog || dialog->objectName() != QStringLiteral("warehouseSealDialog"))
            qFatal("Could not retry five-box sealing after save failure");
        QVector<QDoubleSpinBox *> weights;
        QVector<QComboBox *> sizes;
        for (int slot = 1; slot <= 5; ++slot) {
            auto *weight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight%1").arg(slot));
            auto *size = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize%1").arg(slot));
            if (!weight || !size) qFatal("A physical box is missing its weight or dimensions editor");
            weights.append(weight); sizes.append(size);
        }
        auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealConfirm"));
        auto *copy = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealCopyFirst"));
        auto *error = dialog->findChild<QLabel *>(QStringLiteral("warehouseSealError"));
        if (!confirm || !copy || !error) qFatal("Five-box sealing action is missing");
        confirm->click();
        const bool zeroRejected = dialog->isVisible() && !error->text().isEmpty();
        weights[0]->setValue(19.6);
        bool copiedWeights = true;
        for (auto *weight : weights) copiedWeights = copiedWeights && std::abs(weight->value() - 19.6) < 0.000001;
        confirm->click();
        const bool missingSizeRejected = dialog->isVisible() && !error->text().isEmpty();
        sizes[0]->setCurrentIndex(0);
        bool copiedSizes = true;
        for (auto *size : sizes) copiedSizes = copiedSizes && size->currentText() == QStringLiteral("40x40x60");
        weights[1]->setValue(20.05); sizes[1]->setCurrentIndex(1);
        weights[0]->setValue(19.75);
        sizes[0]->setCurrentIndex(1); sizes[0]->setCurrentIndex(0);
        const bool customPreserved = std::abs(weights[1]->value() - 20.05) < 0.000001
            && sizes[1]->currentText() == QStringLiteral("30x40x60")
            && std::abs(weights[4]->value() - 19.75) < 0.000001;
        copy->click();
        bool copyOverrides = true;
        for (int slot = 1; slot < 5; ++slot)
            copyOverrides = copyOverrides && std::abs(weights[slot]->value() - 19.75) < 0.000001
                && sizes[slot]->currentText() == QStringLiteral("40x40x60");
        weights[1]->setValue(20.05); sizes[1]->setCurrentIndex(1);
        weights[0]->setValue(19.8);
        const bool editsPreservedAfterCopy = std::abs(weights[1]->value() - 20.05) < 0.000001
            && std::abs(weights[4]->value() - 19.8) < 0.000001;
        weights[4]->setValue(0);
        confirm->click();
        const bool fifthWeightRequired = dialog->isVisible() && !error->text().isEmpty();
        weights[4]->setValue(19.8);
        sizes[4]->setCurrentIndex(-1);
        confirm->click();
        const bool fifthSizeRequired = dialog->isVisible() && !error->text().isEmpty();
        sizes[4]->setCurrentIndex(0);
        auto *scroll = dialog->findChild<QScrollArea *>();
        if (!scroll) qFatal("Five-box sealing scroll viewport missing");
        scroll->verticalScrollBar()->setValue(0);
        application.sendPostedEvents(nullptr, QEvent::LayoutRequest);
        application.processEvents();
        bool fiveRowsVisible = true;
        for (int slot = 0; slot < 5; ++slot) {
            const QWidget *viewport = scroll->viewport();
            fiveRowsVisible = fiveRowsVisible
                && viewport->rect().contains(QRect(weights[slot]->mapTo(viewport, QPoint()), weights[slot]->size()))
                && viewport->rect().contains(QRect(sizes[slot]->mapTo(viewport, QPoint()), sizes[slot]->size()));
        }
        sealingValidationPassed = zeroRejected && missingSizeRejected && copiedWeights && copiedSizes
            && customPreserved && copyOverrides && editsPreservedAfterCopy && fifthWeightRequired && fifthSizeRequired
            && fiveRowsVisible;
        dialog->grab().save(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
            .filePath(QStringLiteral("warehouse_seal_dialog.png")));
        confirm->click();
        QTimer::singleShot(0, [] {
            if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
        });
    });
    completeGroup->click();
    application.processEvents();
    if (!sealingValidationPassed)
        return fail(QStringLiteral("五箱称重校验、首箱复制或独立调整失败"));
    if (completeGroup->isEnabled() || !createBoxes->isEnabled())
        return fail(QStringLiteral("五箱一致后整组没有锁定或不能创建下一组"));
    auto *completedDetails = window.findChild<QWidget *>(QStringLiteral("warehouseGroupDetails"));
    if (!completedDetails || !completedDetails->isHidden())
        return fail(QStringLiteral("已完成组没有默认收起"));
    for (QPushButton *button : window.findChildren<QPushButton *>(QStringLiteral("removeButton"))) {
        if (button->isEnabled()) return fail(QStringLiteral("已锁组仍可撤销商品"));
    }

    QFile autosave(autosavePath);
    if (!autosave.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("没有生成自动保存文件：%1").arg(autosavePath));
    const QJsonObject root = QJsonDocument::fromJson(autosave.readAll()).object();
    if (root.value(QStringLiteral("formatVersion")).toInt() != 4)
        return fail(QStringLiteral("自动保存格式不是v4"));
    const QJsonArray records = root.value(QStringLiteral("records")).toArray();
    const QStringList expectedBoxes = {
        QStringLiteral("BX1"), QStringLiteral("BX2"), QStringLiteral("BX3"),
        QStringLiteral("BX4"), QStringLiteral("BX5"), QStringLiteral("BX1"),
        QStringLiteral("BX1"), QStringLiteral("BX3"), QStringLiteral("BX2"),
        QStringLiteral("BX4"), QStringLiteral("BX5"), QStringLiteral("BX2"),
        QStringLiteral("BX3"), QStringLiteral("BX4"), QStringLiteral("BX5")};
    if (records.size() != expectedBoxes.size())
        return fail(QStringLiteral("自动保存记录数错误：%1").arg(records.size()));
    for (int i = 0; i < records.size(); ++i) {
        if (records.at(i).toObject().value(QStringLiteral("box")).toString() != expectedBoxes.at(i))
            return fail(QStringLiteral("第 %1 条记录箱位错误").arg(i + 1));
    }

    const QJsonArray groups = root.value(QStringLiteral("warehouseGroups")).toArray();
    if (groups.size() != 1 || !groups.first().toObject().value(QStringLiteral("completed")).toBool())
        return fail(QStringLiteral("完成状态没有写入自动保存"));
    const QJsonObject seals = root.value(QStringLiteral("sealedBoxes")).toObject();
    if (seals.size() != 5)
        return fail(QStringLiteral("没有为五箱分别保存封箱信息"));
    for (int slot = 1; slot <= 5; ++slot) {
        const QJsonObject seal = seals.value(QStringLiteral("BX%1").arg(slot)).toObject();
        if (std::abs(seal.value(QStringLiteral("weightKg")).toDouble() - (slot == 2 ? 20.05 : 19.8)) > 0.000001
            || seal.value(QStringLiteral("dimensions")).toString() != (slot == 2 ? QStringLiteral("30x40x60") : QStringLiteral("40x40x60"))
            || !QDateTime::fromString(seal.value(QStringLiteral("sealedAt")).toString(), Qt::ISODateWithMs).isValid())
            return fail(QStringLiteral("第%1箱的独立重量、箱规或封箱时间保存错误").arg(slot));
    }

    autosave.close();

    const QString workbook = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("warehouse_group_roundtrip.xlsx"));
    QString selectedWorkbook = workbook;
    QString lastFileMessageTitle;
    QTimer fileDialogs;
    QObject::connect(&fileDialogs, &QTimer::timeout, [&] {
        if (auto *fileDialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            fileDialog->selectFile(selectedWorkbook);
            QMetaObject::invokeMethod(fileDialog, "accept", Qt::DirectConnection);
        } else if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            lastFileMessageTitle = message->windowTitle();
            message->accept();
        }
    });
    fileDialogs.start(10);
    window.findChild<QPushButton *>(QStringLiteral("pushButton_wh_export_list"))->click();
    fileDialogs.stop();
    if (!QFile::exists(workbook)
        || !window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard")).isEmpty())
        return fail(QStringLiteral("完整五箱组没有正确导出并清理本次数据"));
    fileDialogs.start(10);
    window.findChild<QPushButton *>(QStringLiteral("pushButton_wh_load_list"))->click();
    fileDialogs.stop();
    QFile roundtrip(autosavePath);
    if (!roundtrip.open(QIODevice::ReadOnly)) return fail(QStringLiteral("导入后未保存数据"));
    const QJsonObject reloaded = QJsonDocument::fromJson(roundtrip.readAll()).object();
    if (reloaded.value(QStringLiteral("records")).toArray().size() != 15
        || reloaded.value(QStringLiteral("warehouseGroups")) != root.value(QStringLiteral("warehouseGroups"))
        || reloaded.value(QStringLiteral("sealedBoxes")) != root.value(QStringLiteral("sealedBoxes")))
        return fail(QStringLiteral("导出再导入后分组、箱位、数量或五箱封箱信息发生变化"));
    roundtrip.close();

    // Every SKU row agrees that BX5 is unsealed, so only whole-group validation can reject it.
    const QString partialWorkbook = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("warehouse_partial_seals.xlsx"));
    if (!writePartiallySealedWorkbook(workbook, partialWorkbook))
        return fail(QStringLiteral("无法构造同箱资料一致但整组仅四箱封箱的测试装箱单"));
    const QJsonObject beforePartialImport = savedState();
    selectedWorkbook = partialWorkbook;
    lastFileMessageTitle.clear();
    fileDialogs.start(10);
    window.findChild<QPushButton *>(QStringLiteral("pushButton_wh_load_list"))->click();
    fileDialogs.stop();
    selectedWorkbook = workbook;
    const QJsonObject afterPartialImport = savedState();
    if (lastFileMessageTitle != QStringLiteral("分仓封箱信息错误")
        || afterPartialImport.value(QStringLiteral("records")) != beforePartialImport.value(QStringLiteral("records"))
        || afterPartialImport.value(QStringLiteral("sealedBoxes")) != beforePartialImport.value(QStringLiteral("sealedBoxes"))
        || afterPartialImport.value(QStringLiteral("warehouseGroups")) != beforePartialImport.value(QStringLiteral("warehouseGroups")))
        return fail(QStringLiteral("仅四箱封箱的分仓装箱单未被整组拒绝，或拒绝后修改了当前资料"));

    // Restore completed group, then create the next group without altering old boxes.
    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    {
        MainWindow restored;
        const auto restoredCards = restored.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"));
        if (restoredCards.size() != 1
            || restoredCards.first()->findChildren<QWidget *>(QStringLiteral("boxCard")).size() != 5)
            return fail(QStringLiteral("重新打开没有恢复整组五箱"));
        for (QWidget *box : restored.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
            auto *metadata = box->findChild<QLabel *>(QStringLiteral("boxMetadata"));
            const bool second = box->property("boxNumber").toString() == QStringLiteral("BX2");
            if (!metadata || !metadata->text().contains(second ? QStringLiteral("20.050 kg") : QStringLiteral("19.800 kg"))
                || !metadata->text().contains(second ? QStringLiteral("30x40x60") : QStringLiteral("40x40x60")))
                return fail(QStringLiteral("重启后左侧没有恢复各箱重量和箱规"));
        }
    }
    QTimer::singleShot(0, [&] {
        auto *dialog = QApplication::activeModalWidget();
        if (!dialog) return;
        auto *first = dialog->findChild<QLineEdit *>(QStringLiteral("groupBoxInput1"));
        const QString generated = first->text();
        first->setText(QStringLiteral("BX1"));
        auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("confirmCreateGroupButton"));
        confirm->click();
        if (dialog->findChild<QLabel *>(QStringLiteral("groupCreateError"))->text().isEmpty())
            qFatal("reused box ID was accepted");
        first->setText(generated);
        confirm->click();
    });
    createBoxes->click();
    application.processEvents();
    const auto twoGroups = window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"));
    if (twoGroups.size() != 2)
        return fail(QStringLiteral("创建第二组没有按组展示"));
    for (QWidget *card : twoGroups) {
        if (card->findChildren<QWidget *>(QStringLiteral("boxCard")).size() != 5)
            return fail(QStringLiteral("分组明细不是每组固定五箱"));
    }
    for (int slot = 1; slot <= 5; ++slot) {
        scanInput->setPlainText(QStringLiteral("Z123456789"));
        application.processEvents();
    }
    application.sendPostedEvents();
    application.processEvents();
    for (QWidget *box : window.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
        if (!box->isVisible()) continue;
        if (box->height() < 115)
            return fail(QStringLiteral("商品明细卡片被压缩导致文字裁切：%1px").arg(box->height()));
    }
    const QString groupedScreenshot = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("warehouse_grouped_ui.png"));
    window.grab().save(groupedScreenshot);
    for (QWidget *card : window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"))) {
        auto *toggle = card->findChild<QPushButton *>(QStringLiteral("toggleGroupDetails"));
        if (toggle && toggle->isChecked()) toggle->click();
    }
    application.processEvents();
    for (QWidget *card : window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"))) {
        if (card->height() > 350)
            return fail(QStringLiteral("收起商品明细后分组卡片仍占用过多高度"));
    }
    window.grab().save(QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("warehouse_group_overview.png")));

    // Reopening the older sealed group must route edits there while the newer group is pending.
    const auto groupCard = [](MainWindow &owner, int number) -> QWidget * {
        for (auto *card : owner.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard"))) {
            if (card->property("groupNumber").toInt() == number) return card;
        }
        return nullptr;
    };
    const QJsonObject beforeReopen = savedState();
    const QJsonArray beforeGroups = beforeReopen.value(QStringLiteral("warehouseGroups")).toArray();
    auto *firstGroup = groupCard(window, 1);
    auto *reopen = firstGroup ? firstGroup->findChild<QPushButton *>(QStringLiteral("reopenWarehouseGroupButton")) : nullptr;
    if (!reopen || !reopen->isEnabled())
        return fail(QStringLiteral("已有第二组时，第一组没有可用的重开入口"));
    reopen->click();
    const QJsonObject reopened = savedState();
    const QJsonArray reopenedGroups = reopened.value(QStringLiteral("warehouseGroups")).toArray();
    if (reopenedGroups.at(0).toObject().value(QStringLiteral("completed")).toBool(true)
        || reopenedGroups.at(0).toObject().value(QStringLiteral("boxes")) != beforeGroups.at(0).toObject().value(QStringLiteral("boxes"))
        || reopenedGroups.at(1) != beforeGroups.at(1)
        || reopened.value(QStringLiteral("records")) != beforeReopen.value(QStringLiteral("records"))
        || !reopened.value(QStringLiteral("sealedBoxes")).toObject().isEmpty()
        || !boxMap->toPlainText().contains(QStringLiteral("BX1")) || createBoxes->isEnabled())
        return fail(QStringLiteral("重开旧组改变了商品或箱位、未解除整组封箱，或没有选中旧组"));

    auto *secondGroup = groupCard(window, 2);
    auto *activate = secondGroup ? secondGroup->findChild<QPushButton *>(QStringLiteral("activateWarehouseGroupButton")) : nullptr;
    if (!activate || !activate->isEnabled())
        return fail(QStringLiteral("没有切回第二个未完成组的入口"));
    activate->click();
    if (boxMap->toPlainText().contains(QStringLiteral("BX1")))
        return fail(QStringLiteral("切换后仍显示旧组箱位"));
    firstGroup = groupCard(window, 1);
    activate = firstGroup ? firstGroup->findChild<QPushButton *>(QStringLiteral("activateWarehouseGroupButton")) : nullptr;
    if (!activate || !activate->isEnabled())
        return fail(QStringLiteral("没有切回已重开组的入口"));
    activate->click();

    firstGroup = groupCard(window, 1);
    QPushButton *removeFromReopenedBox = nullptr;
    if (firstGroup) {
        for (auto *box : firstGroup->findChildren<QWidget *>(QStringLiteral("boxCard"))) {
            if (box->property("boxNumber").toString() == QStringLiteral("BX2"))
                removeFromReopenedBox = box->findChild<QPushButton *>(QStringLiteral("removeButton"));
        }
    }
    if (!removeFromReopenedBox || !removeFromReopenedBox->isEnabled())
        return fail(QStringLiteral("重开后旧箱商品仍不可删除"));
    const auto *removedCode = removeFromReopenedBox->parentWidget()->findChild<QLabel *>(QStringLiteral("scanCode"));
    if (!removedCode) return fail(QStringLiteral("无法找到将要删除的商品编码"));
    const QString fnskuToReplace = removedCode->text();
    removeFromReopenedBox->click();
    if (savedState().value(QStringLiteral("records")).toArray().size()
        != beforeReopen.value(QStringLiteral("records")).toArray().size() - 1)
        return fail(QStringLiteral("重开后的删除没有保存"));
    bool mismatchRejected = false;
    QTimer::singleShot(0, [&] {
        auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (!message) qFatal("Expected the reopened group to require quantity revalidation");
        mismatchRejected = message->windowTitle() == QStringLiteral("五箱数量不一致");
        message->accept();
    });
    completeGroup->click();
    if (!mismatchRejected) return fail(QStringLiteral("重开后的数量不一致未被拦截"));
    scanInput->setPlainText(fnskuToReplace);
    auto recordsAfterEdit = savedState().value(QStringLiteral("records")).toArray();
    if (recordsAfterEdit.last().toObject().value(QStringLiteral("box")).toString() != QStringLiteral("BX2"))
        return fail(QStringLiteral("补扫没有回到旧组缺少商品的原箱位"));
    for (int slot = 1; slot <= 5; ++slot)
        scanInput->setPlainText(QStringLiteral("R123456789"));
    recordsAfterEdit = savedState().value(QStringLiteral("records")).toArray();
    if (recordsAfterEdit.size() != beforeReopen.value(QStringLiteral("records")).toArray().size() + 5)
        return fail(QStringLiteral("无法向重开的旧组加入新商品"));
    for (int slot = 1; slot <= 5; ++slot) {
        const auto added = recordsAfterEdit.at(recordsAfterEdit.size() - 6 + slot).toObject();
        if (added.value(QStringLiteral("box")).toString() != QStringLiteral("BX%1").arg(slot)
            || added.value(QStringLiteral("fnsku")).toString() != QStringLiteral("R123456789"))
            return fail(QStringLiteral("新商品没有按五箱轮转写入旧组"));
    }

    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    {
        MainWindow restarted;
        auto *reseal = restarted.findChild<QPushButton *>(QStringLiteral("completeBoxButton"));
        auto *restoredBoxMap = restarted.findChild<QTextEdit *>(QStringLiteral("textEdit_wh_box"));
        if (!reseal || !reseal->isEnabled() || !restoredBoxMap
            || !restoredBoxMap->toPlainText().contains(QStringLiteral("BX1")))
            return fail(QStringLiteral("重启后没有恢复旧组的可编辑状态与当前箱位"));
        QTimer::singleShot(0, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != QStringLiteral("warehouseSealDialog"))
                qFatal("Recovered reopened group did not show its sealing dialog");
            auto *weight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight2"));
            auto *size = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize2"));
            auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealConfirm"));
            if (!weight || !size || !confirm || std::abs(weight->value() - 20.05) > 0.000001
                || size->currentText() != QStringLiteral("30x40x60"))
                qFatal("Previous box measurements were not restored in the sealing dialog");
            weight->setValue(21.125);
            size->setCurrentText(QStringLiteral("40x40x60"));
            confirm->click();
            QTimer::singleShot(0, [] {
                auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if (!message) qFatal("Updated five-box sealing was not accepted");
                message->accept();
            });
        });
        reseal->click();
        const QJsonObject resealed = savedState();
        const QJsonArray resealedGroups = resealed.value(QStringLiteral("warehouseGroups")).toArray();
        const QJsonObject freshSeals = resealed.value(QStringLiteral("sealedBoxes")).toObject();
        const QJsonObject secondSeal = freshSeals.value(QStringLiteral("BX2")).toObject();
        const QJsonObject fifthSeal = freshSeals.value(QStringLiteral("BX5")).toObject();
        const QJsonArray allBoxes = resealed.value(QStringLiteral("boxes")).toArray();
        const QJsonArray remainingBoxes = resealedGroups.at(1).toObject().value(QStringLiteral("boxes")).toArray();
        const int activeIndex = resealed.value(QStringLiteral("currentBoxIndex")).toInt(-1);
        if (resealedGroups != beforeGroups || resealed.value(QStringLiteral("records")).toArray() != recordsAfterEdit
            || resealed.value(QStringLiteral("boxes")) != beforeReopen.value(QStringLiteral("boxes"))
            || activeIndex < 0 || activeIndex >= allBoxes.size() || allBoxes.at(activeIndex) != remainingBoxes.at(0)
            || freshSeals.size() != 5 || std::abs(secondSeal.value(QStringLiteral("weightKg")).toDouble() - 21.125) > 0.000001
            || secondSeal.value(QStringLiteral("dimensions")).toString() != QStringLiteral("40x40x60")
            || std::abs(fifthSeal.value(QStringLiteral("weightKg")).toDouble() - 19.8) > 0.000001
            || fifthSeal.value(QStringLiteral("dimensions")).toString() != QStringLiteral("40x40x60")
            || restoredBoxMap->toPlainText().contains(QStringLiteral("BX1")))
            return fail(QStringLiteral("旧组重新封箱后未保留正确的商品和箱规，或未返回未完成的新组"));
    }
    QTimer::singleShot(0, [] {
        if (auto *messageBox = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            if (QAbstractButton *yes = messageBox->button(QMessageBox::Yes))
                yes->click();
        }
    });
    clearData->click();
    application.processEvents();

    QFile clearedAutosave(autosavePath);
    if (!clearedAutosave.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("清空后自动保存文件不可读"));
    const QJsonObject clearedRoot = QJsonDocument::fromJson(clearedAutosave.readAll()).object();
    if (!clearedRoot.value(QStringLiteral("records")).toArray().isEmpty()
        || !clearedRoot.value(QStringLiteral("boxes")).toArray().isEmpty()
        || !clearedRoot.value(QStringLiteral("warehouseGroups")).toArray().isEmpty()
        || !clearedRoot.value(QStringLiteral("sealedBoxes")).toObject().isEmpty())
        return fail(QStringLiteral("清空按钮没有清除扫码记录、箱号或分仓组"));

    if (!window.findChildren<QWidget *>(QStringLiteral("warehouseGroupCard")).isEmpty())
        return fail(QStringLiteral("清空后仍残留分组卡片"));

    // Legacy partial groups are completed atomically, retaining their slot mapping.
    clearedAutosave.close();
    QJsonObject legacy;
    legacy.insert(QStringLiteral("formatVersion"), 3);
    legacy.insert(QStringLiteral("packingMode"), 1);
    legacy.insert(QStringLiteral("boxes"), QJsonArray{QStringLiteral("OLD1"), QStringLiteral("OLD2")});
    QJsonObject partial;
    partial.insert(QStringLiteral("number"), 7);
    partial.insert(QStringLiteral("boxes"), QJsonArray{QStringLiteral("OLD1"), QStringLiteral("OLD2")});
    legacy.insert(QStringLiteral("warehouseGroups"), QJsonArray{partial});
    QFile legacyFile(autosavePath);
    if (!legacyFile.open(QIODevice::WriteOnly)) return fail(QStringLiteral("无法写入旧版测试数据"));
    legacyFile.write(QJsonDocument(legacy).toJson());
    legacyFile.close();
    {
        MainWindow restored;
        auto *create = restored.findChild<QPushButton *>(QStringLiteral("pushButton_wh_create"));
        bool oldBoxesPreserved = false;
        QTimer::singleShot(0, [&] {
            auto *dialog = QApplication::activeModalWidget();
            if (!dialog) return;
            auto *first = dialog->findChild<QLineEdit *>(QStringLiteral("groupBoxInput1"));
            auto *second = dialog->findChild<QLineEdit *>(QStringLiteral("groupBoxInput2"));
            oldBoxesPreserved = first->text() == QStringLiteral("OLD1") && first->isReadOnly()
                && second->text() == QStringLiteral("OLD2") && second->isReadOnly();
            dialog->findChild<QPushButton *>(QStringLiteral("confirmCreateGroupButton"))->click();
        });
        create->click();
        if (!oldBoxesPreserved
            || restored.findChildren<QWidget *>(QStringLiteral("boxCard")).size() != 5)
            return fail(QStringLiteral("旧版半组恢复时箱位发生变化或没有补齐五箱"));
    }

    // Old completed groups retain their item locks and offer weight/dimensions backfill.
    QJsonObject legacyCompleted = root;
    legacyCompleted.insert(QStringLiteral("formatVersion"), 3);
    legacyCompleted.remove(QStringLiteral("sealedBoxes"));
    QFile completedLegacyFile(autosavePath);
    if (!completedLegacyFile.open(QIODevice::WriteOnly))
        return fail(QStringLiteral("无法写入旧版已完成组测试数据"));
    completedLegacyFile.write(QJsonDocument(legacyCompleted).toJson());
    completedLegacyFile.close();
    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    {
        MainWindow restored;
        auto *backfill = restored.findChild<QPushButton *>(QStringLiteral("warehouseGroupSealButton"));
        if (!backfill || !backfill->isEnabled())
            return fail(QStringLiteral("旧版已完成组没有提供五箱重量/箱规补录入口"));
        for (auto *remove : restored.findChildren<QPushButton *>(QStringLiteral("removeButton"))) {
            if (remove->isEnabled()) return fail(QStringLiteral("旧版已完成组因缺少箱重而解锁商品"));
        }
        bool backfillVisited = false;
        QTimer::singleShot(0, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog || dialog->objectName() != QStringLiteral("warehouseSealDialog"))
                qFatal("Legacy backfill did not open five-box sealing");
            auto *weight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight1"));
            auto *size = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize1"));
            auto *fourthWeight = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("warehouseSealWeight4"));
            auto *fourthSize = dialog->findChild<QComboBox *>(QStringLiteral("warehouseSealSize4"));
            auto *confirm = dialog->findChild<QPushButton *>(QStringLiteral("warehouseSealConfirm"));
            if (!weight || !size || !fourthWeight || !fourthSize || !confirm)
                qFatal("Legacy backfill controls missing");
            weight->setValue(18.5); size->setCurrentIndex(0);
            fourthWeight->setValue(18.75); fourthSize->setCurrentIndex(1);
            backfillVisited = true;
            confirm->click();
        });
        backfill->click();
        application.processEvents();
        const QJsonObject filled = savedState();
        const QJsonObject filledSeals = filled.value(QStringLiteral("sealedBoxes")).toObject();
        if (!backfillVisited || filledSeals.size() != 5
            || filled.value(QStringLiteral("records")) != legacyCompleted.value(QStringLiteral("records"))
            || filled.value(QStringLiteral("warehouseGroups")) != legacyCompleted.value(QStringLiteral("warehouseGroups"))
            || restored.findChild<QPushButton *>(QStringLiteral("warehouseGroupSealButton")))
            return fail(QStringLiteral("旧版已完成组补录未保存，或补录改变了扫码记录/完成状态"));
        for (int slot = 1; slot <= 5; ++slot) {
            const auto seal = filledSeals.value(QStringLiteral("BX%1").arg(slot)).toObject();
            if (std::abs(seal.value(QStringLiteral("weightKg")).toDouble() - (slot == 4 ? 18.75 : 18.5)) > 0.000001
                || seal.value(QStringLiteral("dimensions")).toString() != (slot == 4 ? QStringLiteral("30x40x60") : QStringLiteral("40x40x60")))
                return fail(QStringLiteral("旧版组补录后第%1箱资料不正确").arg(slot));
        }
        for (auto *remove : restored.findChildren<QPushButton *>(QStringLiteral("removeButton"))) {
            if (remove->isEnabled()) return fail(QStringLiteral("旧版组补录成功后商品锁定丢失"));
        }
    }

    // Removing a plan must preserve the already packed and sealed warehouse session.
    QJsonObject planFixture = root;
    planFixture.insert(QStringLiteral("packingPlan"), QJsonArray{
        QJsonObject{{QStringLiteral("sku"), QStringLiteral("CLEAR-PLAN-X")},
                    {QStringLiteral("fnsku"), QStringLiteral("X123456789")},
                    {QStringLiteral("plannedQuantity"), 10}},
        QJsonObject{{QStringLiteral("sku"), QStringLiteral("CLEAR-PLAN-Y")},
                    {QStringLiteral("fnsku"), QStringLiteral("Y123456789")},
                    {QStringLiteral("plannedQuantity"), 5}}});
    QFile planFixtureFile(autosavePath);
    if (!planFixtureFile.open(QIODevice::WriteOnly))
        return fail(QStringLiteral("无法写入清除计划测试数据"));
    planFixtureFile.write(QJsonDocument(planFixture).toJson());
    planFixtureFile.close();
    const auto emptyPlanDisplayed = [](MainWindow &owner) {
        auto *contents = owner.findChild<QWidget *>(QStringLiteral("scrollAreaWidgetContents_wh_plan"));
        if (!contents || !contents->findChildren<QPushButton *>(QStringLiteral("planCard")).isEmpty()) return false;
        for (auto *label : contents->findChildren<QLabel *>()) {
            if (label->text().contains(QStringLiteral("暂无装箱计划"))) return true;
        }
        return false;
    };
    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    {
        MainWindow planned;
        auto *clearPlan = planned.findChild<QPushButton *>(QStringLiteral("warehouseClearPackingPlanButton"));
        auto *contents = planned.findChild<QWidget *>(QStringLiteral("scrollAreaWidgetContents_wh_plan"));
        if (!clearPlan || !clearPlan->isEnabled() || !contents
            || contents->findChildren<QPushButton *>(QStringLiteral("planCard")).size() != 2)
            return fail(QStringLiteral("有装箱数据和计划时清除计划入口不可用"));
        const QJsonObject beforeClearPlan = savedState();
        QTimer::singleShot(0, [] {
            auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!message || !message->button(QMessageBox::No)) qFatal("Clear-plan cancellation confirmation missing");
            message->button(QMessageBox::No)->click();
        });
        clearPlan->click();
        if (savedState() != beforeClearPlan || !clearPlan->isEnabled()
            || contents->findChildren<QPushButton *>(QStringLiteral("planCard")).size() != 2)
            return fail(QStringLiteral("取消清除计划仍然修改了装箱数据或计划"));
        QTimer::singleShot(0, [] {
            auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!message || !message->button(QMessageBox::Yes)) qFatal("Clear-plan acceptance confirmation missing");
            message->button(QMessageBox::Yes)->click();
        });
        clearPlan->click();
        application.processEvents();
        const QJsonObject clearedPlanState = savedState();
        if (!clearedPlanState.value(QStringLiteral("packingPlan")).toArray().isEmpty()
            || clearPlan->isEnabled() || !emptyPlanDisplayed(planned))
            return fail(QStringLiteral("确认清除后计划未清空，或计划空状态/按钮禁用未更新"));
        const QStringList retainedFields = {QStringLiteral("records"), QStringLiteral("boxes"),
            QStringLiteral("sealedBoxes"), QStringLiteral("warehouseGroups"),
            QStringLiteral("packingMode"), QStringLiteral("currentBoxIndex")};
        for (const QString &field : retainedFields) {
            if (clearedPlanState.value(field) != beforeClearPlan.value(field))
                return fail(QStringLiteral("清除计划错误地修改了 %1").arg(field));
        }
    }
    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) message->accept();
    });
    {
        MainWindow restarted;
        auto *clearPlan = restarted.findChild<QPushButton *>(QStringLiteral("warehouseClearPackingPlanButton"));
        if (!clearPlan || clearPlan->isEnabled() || !emptyPlanDisplayed(restarted)
            || !savedState().value(QStringLiteral("packingPlan")).toArray().isEmpty())
            return fail(QStringLiteral("重启后已清除的装箱计划重新出现"));
    }
    qInfo() << "warehouse_flow_smoke passed";
    std::puts("warehouse_flow_smoke passed (create/rotate/undo/seal/rollback/lock/restore/xlsx/legacy/clear-plan)");
    return 0;
}
