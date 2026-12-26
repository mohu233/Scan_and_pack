# 扫码装箱

当前版本：**12.19.14**。

[English](#english)

扫码装箱是一款面向仓库和车间作业的 Windows 桌面程序。程序通过扫码枪接收10位 Amazon FNSKU，将商品记录到指定箱号，对照导入的装箱计划实时统计已装数量和差额，并可输出 Excel 装箱单。

界面采用浅色工业看板设计，重点突出当前箱号、最近扫码、已装数量和计划差额，方便操作员在仓库环境中快速确认作业状态。

## 与发货自动化衔接

扫描 FNSKU，封好每个有商品的箱子，再输出 Excel 装箱单。第 001 步可直接读取这份 `.xlsx`，校验 SKU、FNSKU、逐箱数量、重量、箱规和封箱状态后，通过紫鸟创建亚马逊 FBA 货件。[紫鸟仓库刷新助手](https://github.com/mohu233/ziniao-shipping-automation)

在发货项目目录中，把导出的装箱单传给第 001 步。下面以海运为例。空运使用 `--mode air`，只校验文件时加上 `--validate-only`。

```powershell
python "001刷仓库.py" --workbook "装箱单.xlsx" --mode sea
```

第 004 步根据亚马逊货件结果在领星同步 STA，再下载并核对领星装箱单。同一发货批次也用于生成报关和 SKU 推送文件，以及填写物流下单 Excel。

## 主要功能

- 接收10位 FNSKU，扫码成功后立即清空输入框。
- 散货模式提供封箱面板：输入大于0的箱重（kg，保留3位小数），选择40x40x60或30x40x60 cm箱规后封箱；空箱不能封箱。
- 封箱成功后自动创建并切换到下一个未使用的箱号，保留末尾编号的前导零（例如BX009→BX010），无数字后缀的箱号从“原箱号-1”继续。
- 已封箱商品的删除按钮变灰，禁止继续扫码；重量、箱规、封箱时间及锁定状态随自动保存和Excel装箱单保留。旧版装箱单仍可加载。
- 散货模式在左侧装箱明细点击已封箱箱号旁的“开箱调整”，即可切换到该箱，增删商品并修改重量、箱规。程序带入上次的重量和箱规。点击“重新封箱”会保存到原箱号。
- 自动保存失败时取消本次封箱及下一箱创建，保留当前箱供重试。
- 必须先创建箱号，没有箱号时禁止扫码入库并给出提示。
- 提供两种装箱模式：散货模式，以及“5个箱子并行装箱”的分仓模式。
- 分仓模式没有基准箱：点击“创建一组”，一次确认5个箱号（默认连续编号，可修改或批量粘贴），同一 FNSKU 会按各箱实际数量自动分配到当前缺少的箱位，正常顺序为1→2→3→4→5。
- 分仓扫码后以大号文字显示“放入N号位”和实际箱号；完成一组时，先校验5个箱子的 SKU 与数量完全一致，再打开五箱称重封箱窗口。
- 在窗口中逐箱填写大于0的重量（kg，保留3位小数），选择40x40x60或30x40x60 cm箱规。第1箱的重量和箱规会自动带入其余4箱尚未单独修改的对应字段；每箱都可独立调整。点击“将第1箱重量和箱规应用到其余4箱”会覆盖其余4箱的值，并恢复自动带入。
- 5箱信息一起保存成功后，新组才完成并锁定；点击“返回调整”、关闭窗口或自动保存失败，都不会完成新组，已有扫码记录保留。
- 历史已完成分仓组仍保持商品锁定，左侧组卡片提供“补录5箱重量与箱规”入口。输出Excel装箱单前，所有已完成组须补齐封箱资料；重量、箱规和封箱时间支持重启恢复及Excel导入导出。
- 分仓模式在组卡片点击“整组开箱调整”，修改后重新校验五箱并封箱。若有其他未完成组，可在其卡片点击“继续装箱”切换。开箱状态和上次的重量、箱规会随自动保存恢复。
- 可随时使用“清空本次装箱数据”重置扫码记录、箱号和分仓组；装箱计划与索引表不会被删除。
- 在右侧“装箱文件”中选择“清除装箱计划”，可清掉当前计划并保留已有扫码、箱号及封箱信息。
- 分仓明细按组展示，每组固定5个箱位，包含空箱、各箱件数与整组总数；可展开五箱商品明细，完成组默认收起并锁定。散货明细仍按箱号和 FNSKU 汇总。
- 新组须在当前组校验、称重封箱完成后创建；取消、空箱号、重复箱号均不会产生半组数据。兼容补齐旧版本未满五箱的分组，保留原箱位。
- 使用大号、高对比度数字显示装箱数量，并支持“删除一个”。
- 导入包含“SKU、数量”两列的 Excel 装箱计划。
- 将索引表中的 SKU 和 MSKU 视为同一 FNSKU 的别名，兼容空格被替换为下划线的情况。
- 显示计划数量、已装数量和带正负号的差额：
  - 多装：`+N`
  - 少装或未装：`-N`
  - 数量一致：`0`
- 支持导入和输出 `.xlsx` 装箱单，并兼容 Excel/WPS 共享字符串格式。
- 输出装箱单时记录 SKU、FNSKU、数量、箱号和时间戳。
- 通过领星网页登录分页更新扫码装箱使用的 FNSKU、SKU、MSKU 和 ASIN 索引。
- 有变化时备份现有索引，再保存并立即加载更新后的映射。
- 扫码成功后离线语音播报“已装箱”。
- 导入和输出文件时默认打开 Windows 桌面。

## 数据保存位置

程序运行数据保存在当前用户的临时目录：

```text
%TEMP%\扫码入库\
├── fnsku_sku_index.xlsx
└── packing_autosave.json
```

在「领星配置」选择刷仓库已保存的 config.yaml 和 Python 程序。索引更新可使用刷仓库自带的 Python，或本机已安装 PyYAML 和 Playwright 的 Python。点「更新索引表」后在 Chrome 或 Edge 中完成需要的网页验证。索引表和备份保存在上述目录。

## 开发环境

- Windows 10 或 Windows 11
- Qt 6.11.1，或兼容的 Qt 6 版本
- MinGW 13.1 64位
- Qt Widgets、Network、OpenGL Widgets 和 Core private headers
- 生成 Windows 安装包时需要 NSIS

## 使用 Qt Creator 编译

1. 在 Qt Creator 中打开 `untitled.pro`。
2. 选择 Qt 6 MinGW 64位套件。
3. 选择 Debug 或 Release 配置。
4. 编译并运行项目。
5. 如果不是通过安装包运行，需要把 `assets/packed.wav` 复制到程序 EXE 同一目录。

## 命令行编译

在独立的 build 目录中执行，确保 Qt 和 MinGW 已加入 `PATH`：

```powershell
qmake ..\..\untitled.pro -spec win32-g++ "CONFIG+=release"
mingw32-make -j1 release
```

程序使用 Windows 多媒体库播放离线语音。

## 制作安装包

NSIS 脚本位于 `package/installer.nsi`。生成安装包前：

1. 编译 Release 版本。
2. 将主程序复制到 `package/app/扫码入库.exe`。
3. 将 `assets/packed.wav` 复制到 `package/app/packed.wav`。
4. 使用 `windeployqt` 部署 Qt 运行库。
5. 使用 UTF-8 模式编译安装脚本：

```powershell
makensis /INPUTCHARSET UTF8 package\installer.nsi
```

Git 会自动忽略 build 目录、Qt 运行库、编译后的程序和安装包 EXE。

## 项目结构

```text
Scan_and_pack/
├── assets/                离线语音资源
├── package/installer.nsi  NSIS 安装脚本
├── tests/                 五箱轮转自动化烟雾测试
├── main.cpp               程序入口
├── mainwindow.cpp         业务逻辑和界面行为
├── mainwindow.h           主窗口声明
├── mainwindow.ui          Qt Designer 界面
├── untitled.pro           qmake 项目配置
└── untitled_zh_CN.ts      Qt 翻译源文件
```

## 安全说明

- 不要提交 token、cookie、请求头或包含店铺信息的索引表。
- 输出的装箱单属于业务数据，应按仓库数据管理要求妥善保存。
- 领星更新使用本次网页登录会话，账号配置沿用已选择的配置文件。


## 封箱流程验证

`tests/loose_sealing_smoke.pro` 包含封箱校验、自动箱号、逻辑锁定、重启恢复、Excel往返、保存失败回滚及旧版数据兼容测试。运行前须设置 `SCAN_PACK_TEST_RUNTIME` 为全新且已存在的绝对目录，测试只读写该目录；不要指向实际装箱数据目录。测试支持 `SEAL_TEST_WIDTH` / `SEAL_TEST_HEIGHT` 指定验证窗口尺寸。

---

# English

## Scan and Pack

Current version: **12.19.14**.

Scan and Pack is a Windows desktop application for warehouse packing operations. It receives 10-character Amazon FNSKU values from a barcode scanner, assigns scanned units to box numbers, compares packed quantities against an imported packing plan, and exports packing records to Excel.

The interface uses a light industrial dashboard design so operators can quickly see the current box, latest scan, packed quantities, and plan differences in a warehouse or workshop environment.

### Handoff to shipping automation

Scan the FNSKUs, seal every carton that contains items, and export the Excel packing list. Step 001 reads this `.xlsx` directly, validates the SKU, FNSKU, per-carton quantities, weight, dimensions, and seal status, and creates the Amazon FBA shipment through ZiNiao. [ZiNiao Shipping Automation](https://github.com/mohu233/ziniao-shipping-automation)

From the shipping project's directory, pass the exported file to step 001. This example uses ocean freight. Use `--mode air` for air freight or add `--validate-only` to check the file without creating a shipment.

```powershell
python "001刷仓库.py" --workbook "装箱单.xlsx" --mode sea
```

Step 004 uses the Amazon shipment results to sync the STA in Lingxing, then downloads and verifies the Lingxing packing list. The same batch also feeds the customs documents, SKU upload file, and logistics order workbook.

### Features

- Receives 10-character FNSKU scans and clears the input automatically.
- Seals loose-packing boxes after entering a positive weight in kg (three decimals) and selecting 40x40x60 or 30x40x60 cm dimensions. Empty boxes cannot be sealed.
- Automatically creates the next unused box ID, preserving trailing zero padding; IDs without a numeric suffix continue with `-1`.
- Disables deletion and further scanning for sealed boxes. Weight, dimensions, seal time and locks survive autosave/restore and Excel export/import; older packing lists remain compatible.
- In loose-packing mode, click “Reopen for adjustment” next to a sealed box ID in the packing history to select and reopen that box. The previous weight and dimensions are filled in for review. Resealing keeps the original box ID.
- Rolls back sealing and next-box creation if the atomic session save fails.
- Requires a box number before accepting a scan.
- Provides loose-packing mode and a parallel five-box warehouse mode.
- The five-box mode has no reference box: create one complete group of five box IDs first (sequential defaults, editable individually or by bulk paste), then each FNSKU is routed to the box position with the lowest real count (normally 1→2→3→4→5).
- Shows the destination position and box ID prominently after each scan, and validates that all five boxes contain identical SKU quantities before opening the five-box sealing dialog.
- Collects a positive weight in kg (three decimals) and either 40x40x60 or 30x40x60 cm dimensions for each of the five boxes. The first box automatically fills the remaining boxes' weight and dimension fields until those fields are individually adjusted. An “Apply first box to the other four” action replaces all four boxes' values and resumes automatic filling.
- Completes and locks a new warehouse group only after all five boxes' sealing details are saved together. Cancelling the dialog or a failed atomic save leaves the new group unfinished, with its scan records preserved.
- Keeps older completed warehouse groups locked and provides a “Fill in five-box weight and dimensions” action on their history cards. All completed groups need these details before an Excel packing list can be exported; saved details survive restart and Excel export/import.
- In warehouse mode, reopen a completed group from its history card, then validate all five boxes and reseal them after editing. Use “Continue packing” on another unfinished group to switch to it. Autosave preserves reopened boxes and their previous measurements.
- Provides a confirmed “Clear current packing data” action that resets scans, box IDs, and warehouse groups while preserving the packing plan and product index.
- Provides a separate “Clear packing plan” action under packing files that retains scans, boxes, and sealing information.
- Displays warehouse history as five-box groups, including empty boxes, per-box counts, group totals and collapsible item details. Completed groups collapse and lock; loose mode retains box/FNSKU history.
- Creates groups atomically after validating all five IDs, blocks a new group until the active group is completed, and preserves slot mappings when completing partial groups from older sessions.
- Shows large, high-contrast quantities and supports removing one scanned unit.
- Imports an Excel packing plan containing `SKU` and `Quantity`.
- Resolves both SKU and MSKU aliases to the same FNSKU. This handles names that differ only because one system replaces spaces with underscores.
- Displays plan quantity, packed quantity, and a signed difference:
  - over-packed: `+N`
  - under-packed: `-N`
  - complete: `0`
- Imports and exports `.xlsx` packing lists, including Excel shared-string files.
- Saves box numbers and timestamps in exported packing lists.
- Updates the scanner FNSKU, SKU, MSKU, and ASIN index through the signed-in Lingxing website.
- Backs up the previous scanner index before saving any changes.
- Plays an offline Chinese “packed” announcement after a successful scan.
- Defaults file import and export dialogs to the Windows desktop.

### Data location

Runtime data is stored in the current user's temporary directory:

```text
%TEMP%\扫码入库\
├── fnsku_sku_index.xlsx
└── packing_autosave.json
```

In Lingxing settings, choose the config.yaml saved by Shipment Workbench and its bundled Python, or select a local Python with PyYAML and Playwright installed. Choose Update product index and complete any verification in Chrome or Edge. The index and backups are stored in the directory above.

### Requirements

- Windows 10 or Windows 11
- Qt 6.11.1 or a compatible Qt 6 installation
- MinGW 13.1 64-bit
- Qt modules: Widgets, Network, OpenGL Widgets, and Core private headers
- NSIS, only when building the Windows installer

### Build with Qt Creator

1. Open `untitled.pro` in Qt Creator.
2. Select a Qt 6 MinGW 64-bit kit.
3. Configure either Debug or Release.
4. Build and run the project.
5. Copy `assets/packed.wav` next to the executable when running outside the packaged application.

### Command-line build

Run the following commands from a separate build directory with Qt and MinGW available in `PATH`:

```powershell
qmake ..\..\untitled.pro -spec win32-g++ "CONFIG+=release"
mingw32-make -j1 release
```

The project links against the Windows multimedia library for offline audio playback.

### Packaging

The NSIS source is located at `package/installer.nsi`. Before building the installer:

1. Build the Release executable.
2. Copy it to `package/app/扫码入库.exe`.
3. Copy `assets/packed.wav` to `package/app/packed.wav`.
4. Deploy the required Qt runtime libraries with `windeployqt`.
5. Compile the installer script using UTF-8 input:

```powershell
makensis /INPUTCHARSET UTF8 package\installer.nsi
```

Compiled applications, Qt runtime files, build directories, and installer executables are intentionally excluded from Git.

### Project structure

```text
Scan_and_pack/
├── assets/                Offline audio resources
├── package/installer.nsi  NSIS installer definition
├── tests/                 Five-box routing smoke test
├── main.cpp               Application entry point
├── mainwindow.cpp         Business logic and UI behavior
├── mainwindow.h           Main window declarations
├── mainwindow.ui          Qt Designer interface
├── untitled.pro           qmake project configuration
└── untitled_zh_CN.ts      Qt translation source
```

### Security notes

- Do not commit `token.txt`, cookies, authentication headers, or generated seller index files.
- Treat exported packing lists as operational business data.
- Each index refresh uses the current website session and the saved account selected in Lingxing settings.


### Sealing workflow test

Build `tests/loose_sealing_smoke.pro` and set `SCAN_PACK_TEST_RUNTIME` to a fresh, existing absolute directory before running it. This isolates all test data from production sessions. Optional `SEAL_TEST_WIDTH` and `SEAL_TEST_HEIGHT` select the window size. The test covers validation, sequential IDs, logical locks, restart, Excel roundtrip, save-failure rollback and legacy data.
