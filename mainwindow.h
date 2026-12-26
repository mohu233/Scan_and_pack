#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QByteArray>
#include <QDateTime>
#include <QVector>
#include <QHash>
#include <QSet>
#include <QTemporaryDir>

QT_BEGIN_NAMESPACE
namespace Ui {
class MainWindow;
}
QT_END_NAMESPACE

class QVBoxLayout;
class QJsonArray;
class QProcess;
class QWidget;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QTextEdit;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private:
    struct ProductIndexRecord {
        QString fnsku;
        QString sku;
        QString msku;
        QString asin;
        QString title;
        QString seller;
        QString imageUrl;
    };

    struct ScanRecord {
        QString fnsku;
        QString sku;
        QString title;
        QString box;
        QDateTime scannedAt;
        int packingMode = 0;
        int warehouseGroup = 0;
        int warehouseSlot = 0;
    };

    struct PackingPlanItem {
        QString sku;
        QString fnsku;
        int plannedQuantity = 0;
    };

    enum class PackingMode {
        Loose = 0,
        Warehouse = 1
    };

    struct WarehouseGroup {
        int number = 0;
        QStringList boxIds;
        bool completed = false;
    };

    struct BoxSealInfo {
        double weightKg = 0;
        QString dimensions;
        QDateTime sealedAt;
    };

    void createBox();
    void sealCurrentBox();
    void reopenBox(const QString &box);
    void updateSealUi();
    QString nextBoxNumber(const QString &box) const;
    bool isBoxLocked(const QString &box) const;
    void createWarehouseGroup();
    void focusPackingInput();
    void switchBox(int offset);
    void processScanInput();
    void addRecord(const ScanRecord &record);
    void rebuildHistory();
    void clearRecords();
    void confirmClearPackingData();
    void confirmClearPackingPlan();
    void exportPackingList();
    void exportUnifiedPackingList();
    void importUnifiedPackingPlan();
    void loadPackingList();
    void loadPackingListLegacy();
    void exportPackingPlanTemplate();
    void importPackingPlan();
    void rebuildPackingPlan();
    void showPackingLocations(const QString &sku, const QString &fnsku);
    bool saveSessionState();
    void restoreSessionState();
    void setPackingMode(int index);
    void updateModeUi();
    void completeWarehouseGroup();
    void activateWarehouseGroup(int number);
    bool enterWarehouseSealInfo(WarehouseGroup &group);
    bool warehouseGroupSealed(const WarehouseGroup &group) const;
    WarehouseGroup *warehouseGroupForBox(const QString &box);
    const WarehouseGroup *warehouseGroupForBox(const QString &box) const;
    WarehouseGroup *openWarehouseGroup();
    const WarehouseGroup *openWarehouseGroup() const;
    QHash<QString, int> countsForBox(const QString &box) const;
    bool isWarehouseBoxLocked(const QString &box) const;
    bool warehouseGroupComplete(const WarehouseGroup &group) const;
    QString warehouseMismatchText(const WarehouseGroup &group) const;
    bool validateWarehousePlan(const QVector<PackingPlanItem> &plan, QString *message) const;
    QVBoxLayout *activeHistoryLayout() const;
    QVBoxLayout *activePackingPlanLayout() const;
    QWidget *activeHistoryContents() const;
    QWidget *activePackingPlanContents() const;
    QScrollArea *activeHistoryScrollArea() const;
    QScrollArea *activePackingPlanScrollArea() const;
    QTextEdit *activeScanInput() const;
    QTextEdit *activeBoxDisplay() const;
    QLineEdit *activeBoxInput() const;
    QLabel *activeCurrentScanLabel() const;
    void updateIndexUi(int count);
    void setIndexSyncUi(bool syncing, const QString &text = QString());
    void applyIndustrialStyle();
    bool configureLingxingIndex();
    void finishWebIndex(const QString &error);
    QString applyWebIndex(const QJsonArray &rows, QString &summary);
    QString readProductIndexXlsx(const QString &path, QHash<QString, ProductIndexRecord> &index) const;
    bool writeProductIndexXlsx(const QString &path, const QHash<QString, ProductIndexRecord> &index) const;
    void loadProductIndexXlsx();

private slots:
    void on_pushButton_8_clicked();
    void on_pushButton_9_clicked();

private:
    Ui::MainWindow *ui;
    QVBoxLayout *historyLayout = nullptr;
    QVBoxLayout *warehouseHistoryLayout = nullptr;
    QVBoxLayout *packingPlanLayout = nullptr;
    QVBoxLayout *warehousePackingPlanLayout = nullptr;
    QPushButton *clearPackingPlanButton = nullptr;
    QPushButton *warehouseClearPackingPlanButton = nullptr;
    QVector<ScanRecord> records;
    QVector<PackingPlanItem> packingPlan;
    QStringList boxes;
    QHash<QString, BoxSealInfo> sealedBoxes;
    // Previous measurements for open boxes. Only sealedBoxes locks a box.
    QHash<QString, BoxSealInfo> reopenedBoxes;
    QString sealEditingBox;
    int currentBoxIndex = -1;
    QHash<QString, ProductIndexRecord> productIndex;
    QTemporaryDir indexWorkerDirectory;
    QProcess *indexProcess = nullptr;
    QByteArray indexProgressBuffer;
    PackingMode packingMode = PackingMode::Loose;
    QVector<WarehouseGroup> warehouseGroups;
    QSet<int> expandedWarehouseGroups;
    QSet<int> collapsedWarehouseGroups;
    bool restoringSession = false;
};
#endif // MAINWINDOW_H
