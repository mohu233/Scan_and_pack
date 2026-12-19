#include "../mainwindow.h"
#include <QApplication>
#include <QAbstractButton>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFontDatabase>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTextEdit>
#include <QTimer>
#include <QTest>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>
#include <cstdio>
#include <cmath>
#include <algorithm>

namespace {
int fail(const char *message) { std::fprintf(stderr, "%s\n", message); return 1; }
void closeMessage() {
    QTimer::singleShot(0, [] {
        if (auto *message = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            message->accept();
    });
}
}
#define CHECK(condition, message) do { if (!(condition)) return fail(message); } while (false)

int main(int argc, char **argv)
{
    // A fresh, explicit test directory prevents reading or changing production packing data.
    const QByteArray runtime = qgetenv("SCAN_PACK_TEST_RUNTIME");
    CHECK(!runtime.isEmpty(), "Set SCAN_PACK_TEST_RUNTIME to a fresh test directory before running");
    const QString directory = qEnvironmentVariable("SCAN_PACK_TEST_RUNTIME");
    CHECK(QDir::isAbsolutePath(directory) && QDir(directory).exists(), "Test runtime must exist and be absolute");
    const QString autosavePath = QDir(directory).filePath(QStringLiteral("扫码入库/packing_autosave.json"));
    CHECK(!QFile::exists(autosavePath), "Test runtime already contains packing data; choose a fresh directory");
    qputenv("TEMP", runtime); qputenv("TMP", runtime);
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyh.ttc"));
    QFontDatabase::addApplicationFont(QStringLiteral("C:/Windows/Fonts/msyhbd.ttc"));
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 10));
    MainWindow window;
    window.resize(qEnvironmentVariableIntValue("SEAL_TEST_WIDTH") > 0 ? qEnvironmentVariableIntValue("SEAL_TEST_WIDTH") : 1400,
                  qEnvironmentVariableIntValue("SEAL_TEST_HEIGHT") > 0 ? qEnvironmentVariableIntValue("SEAL_TEST_HEIGHT") : 900);
    window.show(); app.processEvents();
    auto *boxInput = window.findChild<QLineEdit *>(QStringLiteral("lineEdit"));
    auto *create = window.findChild<QPushButton *>(QStringLiteral("pushButton_5"));
    auto *scan = window.findChild<QTextEdit *>(QStringLiteral("textEdit"));
    auto *boxDisplay = window.findChild<QTextEdit *>(QStringLiteral("textEdit_2"));
    auto *weight = window.findChild<QDoubleSpinBox *>(QStringLiteral("sealWeightInput"));
    auto *size = window.findChild<QComboBox *>(QStringLiteral("sealSizeCombo"));
    auto *seal = window.findChild<QPushButton *>(QStringLiteral("sealBoxButton"));
    auto *message = window.findChild<QLabel *>(QStringLiteral("sealBoxMessage"));
    CHECK(boxInput && create && scan && boxDisplay && weight && size && seal && message, "Sealing controls missing");
    auto createBox = [&](const QString &box) { boxInput->setText(box); create->click(); app.processEvents(); };
    auto readState = [&] {
        QFile f(autosavePath);
        if (!f.open(QIODevice::ReadOnly)) qFatal("Cannot read isolated test autosave");
        return QJsonDocument::fromJson(f.readAll()).object();
    };
    auto checkLocked = [&](const QString &box, bool locked, QWidget &owner) {
        bool found = false;
        for (QWidget *card : owner.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
            if (card->property("boxNumber").toString() != box) continue;
            for (QPushButton *button : card->findChildren<QPushButton *>(QStringLiteral("removeButton"))) {
                found = true;
                if (button->isEnabled() == locked) return false;
            }
        }
        return found;
    };
    CHECK(!seal->isEnabled(), "Sealing enabled before a box exists");
    createBox(QStringLiteral("BX009"));
    auto *weightEditor = weight->findChild<QLineEdit *>();
    CHECK(weightEditor, "Weight editor missing");
    QTest::mouseClick(weightEditor, Qt::LeftButton);
    app.processEvents();
    QTest::keyClicks(weightEditor, "19.6");
    weight->interpretText();
    CHECK(std::abs(weight->value() - 19.6) < 0.000001, "Typing into an empty weight did not replace the prompt");
    QTest::mouseClick(weightEditor, Qt::LeftButton);
    app.processEvents();
    CHECK(weightEditor->selectedText() == weight->cleanText(), "Repeated weight click did not select the numeric value");
    QTest::keyClicks(weightEditor, "20.5");
    weight->interpretText();
    CHECK(std::abs(weight->value() - 20.5) < 0.000001, "Typing a new weight appended to the old value");
    boxInput->setFocus();
    weight->setFocus(Qt::TabFocusReason);
    app.processEvents();
    CHECK(weightEditor->selectedText() == weight->cleanText(), "Keyboard focus did not select the weight");
    weight->setValue(2.375); size->setCurrentIndex(0); seal->click();
    CHECK(readState().value("sealedBoxes").toObject().isEmpty(), "Empty box was sealed");
    weight->setValue(0); size->setCurrentIndex(-1);
    scan->setPlainText(QStringLiteral("X123456789"));
    scan->setPlainText(QStringLiteral("X123456789"));
    scan->setPlainText(QStringLiteral("Y123456789"));
    seal->click();
    CHECK(readState().value("sealedBoxes").toObject().isEmpty(), "Zero weight accepted");
    weight->setValue(2.375); seal->click();
    CHECK(readState().value("sealedBoxes").toObject().isEmpty(), "Missing box size accepted");
    createBox(QStringLiteral("BX010"));
    createBox(QStringLiteral("BX009"));
    weight->setValue(2.375); size->setCurrentIndex(0); seal->click(); app.processEvents();
    const QJsonObject firstSeal = readState().value("sealedBoxes").toObject().value("BX009").toObject();
    CHECK(std::abs(firstSeal.value("weightKg").toDouble() - 2.375) < 0.000001, "Wrong sealed weight");
    CHECK(firstSeal.value("dimensions").toString() == QStringLiteral("40x40x60"), "Wrong sealed dimensions");
    CHECK(!firstSeal.value("sealedAt").toString().isEmpty(), "Seal timestamp missing");
    CHECK(boxDisplay->toPlainText() == QStringLiteral("BX011"), "Next ID did not preserve zero padding or skip used ID");
    CHECK(weight->value() == 0 && size->currentIndex() == -1 && scan->isEnabled(), "New box inherited old weight or was locked");
    CHECK(checkLocked(QStringLiteral("BX009"), true, window), "Sealed delete buttons are enabled");
    const int initialCount = readState().value("records").toArray().size();
    createBox(QStringLiteral("BX009"));
    CHECK(!scan->isEnabled() && !seal->isEnabled() && weight->value() == 2.375, "Viewing sealed box unlocks it");
    closeMessage(); scan->setPlainText(QStringLiteral("Z123456789"));
    CHECK(readState().value("records").toArray().size() == initialCount, "Sealed box accepted a scan");
    QPushButton *lockedRemove = nullptr;
    for (QWidget *card : window.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
        if (card->property("boxNumber").toString() == QStringLiteral("BX009"))
            lockedRemove = card->findChild<QPushButton *>(QStringLiteral("removeButton"));
    }
    CHECK(lockedRemove, "No delete button found");
    closeMessage();
    QMetaObject::invokeMethod(lockedRemove, "clicked", Qt::DirectConnection, Q_ARG(bool, false));
    createBox(QStringLiteral("BX009")); // Persist current memory state to verify the guard, not just the disabled UI.
    CHECK(readState().value("records").toArray().size() == initialCount, "Logical delete guard failed");
    app.processEvents();
    auto *panel = window.findChild<QWidget *>(QStringLiteral("sealBoxPanel"));
    CHECK(panel && panel->rect().contains(QRect(weight->mapTo(panel, QPoint()), weight->size()))
          && panel->rect().contains(QRect(seal->mapTo(panel, QPoint()), seal->size())), "Sealing controls are clipped");
    window.grab().save(QDir(directory).filePath(QStringLiteral("seal_box_locked.png")));
    createBox(QStringLiteral("BX011")); scan->setPlainText(QStringLiteral("X123456789"));
    weight->setValue(1.25); size->setCurrentIndex(1); seal->click(); app.processEvents();
    CHECK(boxDisplay->toPlainText() == QStringLiteral("BX012"), "Second seal failed to advance");
    CHECK(readState().value("sealedBoxes").toObject().value("BX011").toObject().value("dimensions").toString()
          == QStringLiteral("30x40x60"), "Second box size lost");
    scan->setPlainText(QStringLiteral("X123456789")); // Keep one box open to verify mixed sealed/open Excel rows.
    auto currentCardBox = [&] {
        QString highlighted;
        for (QWidget *card : window.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
            if (!card->property("current").toBool()) continue;
            if (!highlighted.isEmpty()) return QStringLiteral("multiple");
            highlighted = card->property("boxNumber").toString();
        }
        return highlighted;
    };
    auto *previousBox = window.findChild<QPushButton *>(QStringLiteral("pushButton_3"));
    auto *nextBox = window.findChild<QPushButton *>(QStringLiteral("pushButton_4"));
    CHECK(previousBox && nextBox && currentCardBox() == QStringLiteral("BX012"), "Current box highlight missing");
    previousBox->click();
    CHECK(currentCardBox() == QStringLiteral("BX011"), "Previous box highlight did not follow navigation");
    nextBox->click();
    CHECK(currentCardBox() == QStringLiteral("BX012"), "Next box highlight did not follow navigation");
    const QJsonObject sealedState = readState();
    const QJsonObject expectedSeals = sealedState.value("sealedBoxes").toObject();
    CHECK(sealedState.value("formatVersion").toInt() == 4, "Wrong autosave version");
    QTest::qWait(20);
    auto cards = window.findChildren<QWidget *>(QStringLiteral("boxCard"));
    std::sort(cards.begin(), cards.end(), [](QWidget *a, QWidget *b) { return a->y() < b->y(); });
    for (int i = 0; i < cards.size(); ++i) {
        if (i > 0)
            CHECK(cards.at(i - 1)->geometry().bottom() < cards.at(i)->geometry().top(), "Enlarged history cards overlap");
        for (QWidget *row : cards.at(i)->findChildren<QWidget *>(QStringLiteral("scanRow")))
            CHECK(cards.at(i)->rect().contains(row->geometry()), "Enlarged product row is clipped by its box card");
        for (QLabel *code : cards.at(i)->findChildren<QLabel *>(QStringLiteral("scanCode")))
            CHECK(code->fontMetrics().horizontalAdvance(code->text()) <= code->contentsRect().width(), "Enlarged FNSKU is clipped");
    }
    window.grab().save(QDir(directory).filePath(QStringLiteral("seal_box_next.png")));
    closeMessage();
    {
        MainWindow restored;
        CHECK(checkLocked(QStringLiteral("BX009"), true, restored), "Restart did not restore locks");
        CHECK(restored.findChild<QTextEdit *>(QStringLiteral("textEdit_2"))->toPlainText() == QStringLiteral("BX012"),
              "Restart did not restore the new active box");
    }

    QString workbook = QDir(directory).filePath(QStringLiteral("sealed_packing.xlsx"));
    QTimer dialogs;
    QObject::connect(&dialogs, &QTimer::timeout, [&] {
        if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
            dialog->selectFile(workbook);
            QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
        } else if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
            QFile log(QDir(directory).filePath(QStringLiteral("dialogs.jsonl")));
            if (log.open(QIODevice::WriteOnly | QIODevice::Append))
                log.write(QJsonDocument(QJsonObject{{"title", dialog->windowTitle()}, {"text", dialog->text()}}).toJson(QJsonDocument::Compact) + '\n');
            dialog->accept();
        }
    });
    dialogs.start(10); window.findChild<QPushButton *>(QStringLiteral("pushButton_6"))->click(); dialogs.stop();
    CHECK(QFile::exists(workbook) && readState().value("sealedBoxes").toObject().isEmpty(), "Export did not clear seal data");
    CHECK(weight->value() == 0 && size->currentIndex() == -1, "Export left stale sealing inputs");
    dialogs.start(10); window.findChild<QPushButton *>(QStringLiteral("pushButton_7"))->click(); dialogs.stop();
    CHECK(readState().value("sealedBoxes").toObject() == expectedSeals, "XLSX roundtrip lost seal metadata");
    CHECK(readState().value("records").toArray().size() == initialCount + 2, "XLSX roundtrip changed quantities");
    CHECK(checkLocked(QStringLiteral("BX011"), true, window), "XLSX import unlocked box");
    CHECK(checkLocked(QStringLiteral("BX012"), false, window), "XLSX import locked an open box");

    // Invalid sealing metadata must reject the whole workbook without altering current packing data.
    const QString badWorkbook = QDir(directory).filePath(QStringLiteral("bad_sealed_packing.xlsx"));
    QZipReader zip(workbook); QZipWriter output(badWorkbook);
    for (const auto &entry : zip.fileInfoList()) {
        if (!entry.isFile) continue;
        QByteArray data = zip.fileData(entry.filePath);
        if (entry.filePath == QLatin1String("xl/worksheets/sheet1.xml")) data.replace("2.375", "0.000");
        output.addFile(entry.filePath, data);
    }
    output.close(); zip.close();
    const QJsonObject beforeBadImport = readState();
    workbook = badWorkbook;
    dialogs.start(10); window.findChild<QPushButton *>(QStringLiteral("pushButton_7"))->click(); dialogs.stop();
    CHECK(readState() == beforeBadImport, "Bad seal metadata partially replaced current data");

    // Save failure must roll back both locking and automatic box creation.
    createBox(QStringLiteral("FAIL1")); scan->setPlainText(QStringLiteral("Z123456789"));
    weight->setValue(3.5); size->setCurrentIndex(0);
    const QString backup = autosavePath + QStringLiteral(".bak");
    CHECK(QFile::rename(autosavePath, backup) && QDir().mkdir(autosavePath), "Cannot prepare write-failure test");
    seal->click();
    const bool rollbackUi = boxDisplay->toPlainText() == QStringLiteral("FAIL1") && seal->isEnabled()
        && message->text().contains(QStringLiteral("保存失败"));
    CHECK(QDir().rmdir(autosavePath) && QFile::rename(backup, autosavePath), "Cannot restore isolated autosave");
    CHECK(rollbackUi, "Save failure did not roll back seal operation");
    createBox(QStringLiteral("FAIL1"));
    CHECK(!readState().value("sealedBoxes").toObject().contains("FAIL1")
          && !readState().value("boxes").toArray().contains(QStringLiteral("FAIL2")), "Save failure left a locked box or next box");
    // Non-numeric IDs have an explicit, deterministic suffix sequence.
    createBox(QStringLiteral("CARTON")); scan->setPlainText(QStringLiteral("Z123456789"));
    weight->setValue(3.5); size->setCurrentIndex(0); seal->click();
    CHECK(boxDisplay->toPlainText() == QStringLiteral("CARTON-1"), "Non-numeric box ID did not advance");

    // Open a different sealed box directly from its history card.
    const QString carton = QStringLiteral("CARTON");
    const QString cartonNext = QStringLiteral("CARTON-1");
    const QString otherSealedBox = QStringLiteral("BX009");
    scan->setPlainText(QStringLiteral("B123456789"));
    app.processEvents();
    const auto reopenButtonFor = [](QWidget &owner, const QString &box) -> QPushButton * {
        for (QWidget *card : owner.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
            if (card->property("boxNumber").toString() == box)
                return card->findChild<QPushButton *>(QStringLiteral("reopenBoxButton"));
        }
        return nullptr;
    };
    const auto canReopen = [&](QWidget &owner, const QString &box) {
        const auto *button = reopenButtonFor(owner, box);
        return button && !button->isHidden() && button->isEnabled();
    };
    CHECK(currentCardBox() == cartonNext && scan->isEnabled() && seal->isEnabled(), "New carton is not selected and editable");
    CHECK(canReopen(window, carton) && canReopen(window, otherSealedBox) && !canReopen(window, cartonNext),
          "Only sealed box cards should offer opening");
    CHECK(!panel->findChild<QPushButton *>(QStringLiteral("reopenBoxButton")), "Right panel still has an open box button");
    auto *history = window.findChild<QScrollArea *>(QStringLiteral("scrollArea"));
    auto *targetButton = reopenButtonFor(window, carton);
    CHECK(history && targetButton, "Packing history or target button missing");
    history->ensureWidgetVisible(targetButton);
    app.processEvents();
    CHECK(history->viewport()->rect().contains(QRect(targetButton->mapTo(history->viewport(), QPoint()), targetButton->size())),
          "Open button is clipped in packing history");
    window.grab().save(QDir(directory).filePath(QStringLiteral("reopen_box_card.png")));
    const QJsonObject beforeReopen = readState();
    const QJsonArray cartonRecords = beforeReopen.value("records").toArray();
    const QJsonArray cartonBoxes = beforeReopen.value("boxes").toArray();

    CHECK(QFile::rename(autosavePath, backup) && QDir().mkdir(autosavePath), "Cannot prepare reopen write-failure test");
    QTest::mouseClick(targetButton, Qt::LeftButton);
    app.processEvents();
    const bool reopenRolledBack = boxDisplay->toPlainText() == cartonNext && currentCardBox() == cartonNext
        && scan->isEnabled() && seal->isEnabled() && canReopen(window, carton) && checkLocked(carton, true, window);
    CHECK(QDir().rmdir(autosavePath) && QFile::rename(backup, autosavePath), "Cannot restore autosave after failed reopening");
    CHECK(reopenRolledBack && readState() == beforeReopen, "Save failure changed the selected box or unlocked the target");

    QTest::mouseClick(targetButton, Qt::LeftButton);
    app.processEvents();
    const QJsonObject afterReopen = readState();
    CHECK(!afterReopen.value("sealedBoxes").toObject().contains(carton)
          && afterReopen.value("reopenedBoxes").toObject().contains(carton), "Reopening was not persisted");
    CHECK(afterReopen.value("boxes").toArray() == cartonBoxes
          && afterReopen.value("records").toArray() == cartonRecords, "Reopening changed boxes or scan records");
    CHECK(cartonBoxes.at(afterReopen.value("currentBoxIndex").toInt(-1)).toString() == carton,
          "Reopening did not persist the selected target box");
    CHECK(boxDisplay->toPlainText() == carton && currentCardBox() == carton && scan->isEnabled() && seal->isEnabled()
          && checkLocked(carton, false, window), "Reopening did not select and unlock the target box");
    const auto *openedCardButton = reopenButtonFor(window, carton);
    CHECK((!openedCardButton || openedCardButton->isHidden()) && canReopen(window, otherSealedBox)
          && checkLocked(otherSealedBox, true, window), "Reopening changed the open button on the wrong card");
    CHECK(weight->isEnabled() && size->isEnabled() && std::abs(weight->value() - 3.5) < 0.000001
          && size->currentText() == QStringLiteral("40x40x60"), "Reopened box lost its prior measurements");

    const QString addedCode = QStringLiteral("A123456789");
    scan->setPlainText(addedCode);
    CHECK(readState().value("records").toArray().size() == cartonRecords.size() + 1, "Reopened box did not accept a scan");
    QPushButton *removeAdded = nullptr;
    for (QWidget *card : window.findChildren<QWidget *>(QStringLiteral("boxCard"))) {
        if (card->property("boxNumber").toString() != carton)
            continue;
        for (QWidget *row : card->findChildren<QWidget *>(QStringLiteral("scanRow"))) {
            const auto *label = row->findChild<QLabel *>(QStringLiteral("scanCode"));
            if (label && label->text() == addedCode)
                removeAdded = row->findChild<QPushButton *>(QStringLiteral("removeButton"));
        }
    }
    CHECK(removeAdded && removeAdded->isEnabled(), "Reopened box could not remove a newly scanned item");
    removeAdded->click();
    CHECK(readState().value("records").toArray() == cartonRecords, "Removing a scan changed unrelated records");

    closeMessage();
    {
        MainWindow restored;
        auto *restoredBox = restored.findChild<QTextEdit *>(QStringLiteral("textEdit_2"));
        auto *restoredScan = restored.findChild<QTextEdit *>(QStringLiteral("textEdit"));
        auto *restoredWeight = restored.findChild<QDoubleSpinBox *>(QStringLiteral("sealWeightInput"));
        auto *restoredSize = restored.findChild<QComboBox *>(QStringLiteral("sealSizeCombo"));
        auto *restoredSeal = restored.findChild<QPushButton *>(QStringLiteral("sealBoxButton"));
        CHECK(restoredBox && restoredScan && restoredWeight && restoredSize && restoredSeal, "Reopened box controls missing after restart");
        CHECK(restoredBox->toPlainText() == carton && restoredScan->isEnabled() && restoredSeal->isEnabled()
              && checkLocked(carton, false, restored), "Restart did not keep the reopened box selected and editable");
        CHECK(std::abs(restoredWeight->value() - 3.5) < 0.000001
              && restoredSize->currentText() == QStringLiteral("40x40x60"), "Restart lost the reopened box measurements");
        restoredWeight->setValue(4.125);
        restoredSize->setCurrentIndex(1);
        restoredSeal->click();
        const QJsonObject resealed = readState();
        const QJsonObject updatedSeal = resealed.value("sealedBoxes").toObject().value(carton).toObject();
        CHECK(!resealed.value("reopenedBoxes").toObject().contains(carton)
              && std::abs(updatedSeal.value("weightKg").toDouble() - 4.125) < 0.000001
              && updatedSeal.value("dimensions").toString() == QStringLiteral("30x40x60"), "Resealing did not save the corrected measurements");
        CHECK(resealed.value("boxes").toArray() == cartonBoxes && resealed.value("records").toArray() == cartonRecords
              && restoredBox->toPlainText() == carton && !restoredScan->isEnabled() && checkLocked(carton, true, restored),
              "Reseal changed the selected box or its contents, or failed to lock it");
        const auto *resealedButton = reopenButtonFor(restored, carton);
        CHECK(resealedButton && resealedButton->isEnabled(), "Resealing did not restore the card's open button");
    }


    QJsonObject legacy = readState(); legacy.remove("sealedBoxes"); legacy.insert("formatVersion", 3);
    {
        QFile f(autosavePath); CHECK(f.open(QIODevice::WriteOnly), "Cannot write legacy fixture");
        f.write(QJsonDocument(legacy).toJson());
    }
    closeMessage();
    {
        MainWindow restored;
        CHECK(checkLocked(QStringLiteral("BX009"), false, restored), "Legacy autosave incorrectly locked loose boxes");
    }
    QTimer::singleShot(0, [] {
        if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
            if (auto *yes = dialog->button(QMessageBox::Yes)) yes->click();
    });
    window.findChild<QPushButton *>(QStringLiteral("pushButton_clear_data"))->click();
    CHECK(readState().value("sealedBoxes").toObject().isEmpty()
          && readState().value("reopenedBoxes").toObject().isEmpty() && readState().value("boxes").toArray().isEmpty(),
          "Clear packing data left sealing state behind");
    CHECK(!seal->isEnabled() && weight->value() == 0 && size->currentIndex() == -1
          && message->text().contains(QStringLiteral("封箱后锁定")), "Cleared panel retained stale sealing status");
    std::puts("loose_sealing_smoke passed (validation/advance/reopen/reseal/restore/xlsx/rollback/legacy)");
    return 0;
}
