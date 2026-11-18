cmake_minimum_required(VERSION 3.22)

project(ImageTool VERSION 0.1.0 LANGUAGES C CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# CorePrivate：HwSimTextImport 解 docx 用 Qt 私有 QZipReader（见该文件头注释）
# QT_NO_PRIVATE_MODULE_WARNING：私有组件在 configure 期会打一条「私有模块」提醒，项目默认静默
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent Svg PrintSupport LinguistTools CorePrivate)

qt_standard_project_setup()

option(BUILD_CORE_TEST "Build the core algorithm console tester" ON)

# 严格警告：只作用于本项目自己的 target，第三方 libwebp 不受影响。
# 新增源文件自动继承（GLOB 收进来的文件属于同一 target）。
function(imagetool_strict_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

# Qt 自带的图片插件没有 WebP，直接静态编入 libwebp 由 ImageIO 调用
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
set(WEBP_BUILD_WEBP_JS OFF CACHE BOOL "" FORCE)
set(WEBP_USE_THREAD OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/libwebp EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------- 源码分层
#
# 四个 target，依赖只允许从下往上指（写反了会直接链接失败，所以这条规则不需要靠自觉）：
#
#   imtool_core   src/core/**                        图片读写、目录扫描、格式化。只碰 Qt Core/Gui + libwebp
#   imtool_algo   src/features/<模块>/**（ui/ 除外）  漂白/压缩/拼图排布/证件照管线。只依赖 core
#   imtool_ui     src/ui/**                          画布、主题、目录树、文件列表等通用控件。不认识具体功能
#   ImageTool     src/app/** + src/features/<模块>/ui/** + main.cpp   把上面三层拼成软件
#
# 归属判据：功能模块的界面代码一律放 <模块>/ui/ 子目录，其余就是纯算法 ——
# 这正是 coretest / griddump 能脱离界面编译的原因（它们只链 core + algo），
# 也是「算法不许 include QWidget」的机械保证：真 include 了就在这几个 target 上直接编译失败。
file(GLOB_RECURSE IMTOOL_SOURCES CONFIGURE_DEPENDS
    "src/*.cpp"
    "src/*.h"
)

set(IMTOOL_CORE_SOURCES ${IMTOOL_SOURCES})
list(FILTER IMTOOL_CORE_SOURCES INCLUDE REGEX "/src/core/")

set(IMTOOL_ALGO_SOURCES ${IMTOOL_SOURCES})
list(FILTER IMTOOL_ALGO_SOURCES INCLUDE REGEX "/src/features/")
list(FILTER IMTOOL_ALGO_SOURCES EXCLUDE REGEX "/ui/")

set(IMTOOL_UI_SOURCES ${IMTOOL_SOURCES})
list(FILTER IMTOOL_UI_SOURCES INCLUDE REGEX "/src/ui/")

# 用「减去前三层」而不是再匹配一次：保证四个集合互不重叠，同一个 .cpp 不会被编两遍
# （静态库重复符号要到最后链接才炸，报错还很难看懂，所以这里宁可用减法兜底）。
set(IMTOOL_APP_SOURCES ${IMTOOL_SOURCES})
list(REMOVE_ITEM IMTOOL_APP_SOURCES
    ${IMTOOL_CORE_SOURCES} ${IMTOOL_ALGO_SOURCES} ${IMTOOL_UI_SOURCES})

add_library(imtool_core STATIC ${IMTOOL_CORE_SOURCES})
add_library(imtool_algo STATIC ${IMTOOL_ALGO_SOURCES})
add_library(imtool_ui STATIC ${IMTOOL_UI_SOURCES})

foreach(layer imtool_core imtool_algo imtool_ui)
    # 全项目统一从 src 根写 include 全路径（"core/io/ImageIO.h"），PUBLIC 让上层直接继承
    target_include_directories(${layer} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    imagetool_strict_warnings(${layer})
endforeach()

# superres 模块：ONNX Runtime C API 头（运行时经 LoadLibrary 加载 dll，不链导入库）
# SYSTEM：第三方头里的宏重定义（_In_reads_ 那一堆 windows.h 已定义过）不该算在我们的
# -Wall -Wextra 账上 —— 走 -isystem 后这些警告只按「系统头」处理，不再刷屏。
target_include_directories(imtool_algo SYSTEM PRIVATE "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/include")

# webp 只在 ImageIO 内部用（Qt 自带的图片插件没有 WebP），所以是 PRIVATE：
# 上层看不到 libwebp 的头文件，但静态库的链接依赖照样往下传。
target_link_libraries(imtool_core PUBLIC Qt6::Core Qt6::Gui PRIVATE webp)
# Concurrent：马赛克素材库的并行解码在算法层里，不在界面层
# dxgi：超分页要枚举本机显卡（DirectML 的 device_id = DXGI 适配器序号），见 GpuAdapters.cpp
# CorePrivate：HwSimTextImport 解 docx 复用 Qt 私有 QZipReader（见该文件头注释，项目钉 Qt 6.10）
target_link_libraries(imtool_algo PUBLIC imtool_core Qt6::Concurrent PRIVATE dxgi Qt6::CorePrivate)
# PrintSupport：UiUtils 的 printImageCentered（居中打印一张图，原本文档漂白/证件照各写一份）
target_link_libraries(imtool_ui PUBLIC imtool_core Qt6::Widgets Qt6::Svg Qt6::PrintSupport)

# Windows 资源管理器/任务栏的 exe 图标来自 RC 资源（app.ico 多尺寸），与代码绘制的窗口图标同图案。
qt_add_executable(ImageTool WIN32 ${IMTOOL_APP_SOURCES} app.rc)

# resources/ 是仓库里所有资源的根，一级只放目录，分两类，命运完全不同：
#   · 运行时素材（hwsim/ mosaic/ …）—— 整目录拷进 <exe>/data/<模块>，软件运行时读它
#   · 构建期输入（icons/ theme/）—— 编进 exe 就完事，分发目录里不该有原件
# 所以「哪些子目录只服务于构建」在这里说一次，下面两处（图标资源 / 素材同步）都引用它。
# ⚠️ 仓库里 resources/<模块>/ 的层级与 <exe>/data/<模块>/ 一一对应（预设只放
#    presets/user 下，目录名一律用英文），同步才可能是一条无脑的 copy_directory。
set(IMTOOL_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons")
set(IMTOOL_THEME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/theme")
set(IMTOOL_RESOURCE_BUILD_ONLY icons theme)

# 图标资源（Phosphor Icons v2.1.1，MIT，圆角饱满的 fill 风格 + 窗口按钮 regular）：
# Theme::icon 经 QSvgRenderer 着色渲染进 QIcon，调用方 API 不变。
# ⚠️ 资源挂在 exe 上而不是真正使用它的 imtool_ui 上：静态库里的 qrc 只靠一个静态初始化对象
#    自注册，链接器发现没人引用它会整段丢掉，运行时 ":/icons/…" 就全是空的。
file(GLOB_RECURSE ICON_FILES RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    CONFIGURE_DEPENDS "${IMTOOL_ICON_DIR}/*.svg")
qt_add_resources(ImageTool "appicons"
    PREFIX "/icons"
    BASE "${IMTOOL_ICON_DIR}"
    FILES ${ICON_FILES})

# 全局样式表（Theme 的 QSS，{{token}} 占位）：与图标同链路编进 exe，
# 运行时经 ":/theme/style.qss" 读取 —— C++ 里不内嵌样式文本。
qt_add_resources(ImageTool "apptheme"
    PREFIX "/theme"
    BASE "${IMTOOL_THEME_DIR}"
    FILES "${IMTOOL_THEME_DIR}/style.qss")

target_include_directories(ImageTool PRIVATE src)
imagetool_strict_warnings(ImageTool)

target_link_libraries(ImageTool PRIVATE
    imtool_ui
    imtool_algo
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Svg
    Qt6::PrintSupport
)

if(BUILD_CORE_TEST)
    # 离线工具只链 core + algo：链不到界面层，所以算法层哪天不小心摸到 QWidget
    # 会立刻在这里报错，而不是等 code review 发现。
    qt_add_executable(coretest tools/coretest.cpp)
    # ⑱ 撤销栈纯语义（CUT11）在 coretest 里自检 —— ui::UndoStack 只依赖 QtCore/QtGui
    # （无 QWidget），所以把**这一个** ui 层 .cpp 单独编进 coretest 是安全的：
    # 不链 imtool_ui（那个带 Widgets/Svg/PrintSupport），分层判据（算法层不许 include
    # QWidget）不受影响 —— 真 include 了照样在这里编译失败。
    target_sources(coretest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/UndoStack.cpp)
    target_link_libraries(coretest PRIVATE imtool_algo)
    imagetool_strict_warnings(coretest)

    # 超分四模式端到端验证 + 效果对比（upscale / matting / face / color），
    # 直接跑真实 ONNX 管线并输出结果图与客观指标，见 tools/srmodes.cpp 顶部用法。
    qt_add_executable(srmodes tools/srmodes.cpp)
    target_link_libraries(srmodes PRIVATE imtool_algo)
    imagetool_strict_warnings(srmodes)

    qt_add_executable(thumb tools/thumb.cpp)
    imagetool_strict_warnings(thumb)
    target_link_libraries(thumb PRIVATE Qt6::Core Qt6::Gui)

    # 网格诊断：直接打印「花式」的格子规划（画布/镶元/列行/竖线间距），
    # 不经过界面截图 —— 对齐参考软件时靠它拿地面真值。
    qt_add_executable(griddump tools/griddump.cpp)
    target_link_libraries(griddump PRIVATE imtool_algo)
    imagetool_strict_warnings(griddump)

    # 抹除算法对照：把四种模式的输出存成 PNG，和原版 GiliSoft 引擎逐像素比对
    # （原版真值由 docs/_awref.ps1 用 32 位 PowerShell 直接调 AntiWatermark.dll 得到）。
    qt_add_executable(inpaintdump tools/inpaintdump.cpp)
    target_link_libraries(inpaintdump PRIVATE imtool_algo)
    imagetool_strict_warnings(inpaintdump)

    # 抹除「边缘毛刺」探针：用界面真正调用的 maskDrawCircle/maskDrawLine 画一笔，
    # 再走真正的 removeRegion，把掩码灰阶直方图 + 洞沿残差写盘 —— 用户报的
    # 「施加后边缘有毛刺」没法用截图复现（要手绘一笔），只能靠它离线量。
    qt_add_executable(seamprobe tools/seamprobe.cpp)
    target_link_libraries(seamprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(seamprobe)

    # 选区叠加层（画布上那层半透明红）渲染探针：同一份掩码分别用「现状写法」和
    # 「非预乘写法」渲染，落盘 + 打扫描线 —— 用来区分「掩码形状不对」还是「叠加渲染不对」。
    qt_add_executable(maskprobe tools/maskprobe.cpp)
    target_link_libraries(maskprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(maskprobe)

    # 抹除算法**逐字节回归安全网**：把五种去除模式在固定图/掩码上的输出哈希打出来。
    # 重构「图像编辑模块」时，它证明抹除效果一个字节都没变（钉死 IMTOOL_TEXTURE_SEED）。
    # 见 tools/erasehash.cpp 顶部用法。
    qt_add_executable(erasehash tools/erasehash.cpp)
    target_link_libraries(erasehash PRIVATE imtool_algo)
    imagetool_strict_warnings(erasehash)

    # 「智能笔」（MobileSAM 点提示分割）离线探针：把 C++ 实现跑出来的掩码落盘，
    # 用来跟原版 MobileSAM/Sam.dll 的输出做 IoU 对照，见 tools/samprobe.cpp 顶部用法。
    qt_add_executable(samprobe tools/samprobe.cpp)
    target_link_libraries(samprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(samprobe)

    # 漫画档（AiAnime）多独立选区离线探针：断言两个相距较远的圆洞都被真正修补，
    # 回归「多选区不起作用」（窗口上限误抄 512 截短并集 bbox），见 tools/animeprobe.cpp。
    qt_add_executable(animeprobe tools/animeprobe.cpp)
    target_link_libraries(animeprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(animeprobe)

    # AI 四档「修补时添加辅助选区」探针：单一选区 × auxHole 开/关，断言洞被修补且
    # 洞外逐字节不变（辅助洞只进模型不写回），见 tools/auxprobe.cpp。
    qt_add_executable(auxprobe tools/auxprobe.cpp)
    target_link_libraries(auxprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(auxprobe)

    # 临时基准：取样修补热点计时（性能调优期间用，调优完成后删除）
    qt_add_executable(samplebench tools/samplebench.cpp)
    target_link_libraries(samplebench PRIVATE imtool_algo)
    imagetool_strict_warnings(samplebench)

    # 页面源列表：页面只活在 ImageTool 可执行里（无库目标），凡是要构造**真页面**的探针
    # （zoomprobe / paramgate / savegate / sheetgate / …）都复用它。
    # ⚠️ MainWindow.h 也要排：AUTOMOC 会扫目标里的头文件，moc 出 MainWindow 的代码却链不到
    #    它的 .cpp ⇒ 一堆 undefined reference。页面不依赖 MainWindow，排掉两头文件安全。
    # edit 页也排掉：它走 EditSession 会话模型，参数直接喂画布、没有引擎 Params 可对照，
    # 而且带上它会让每个 gate 都多编 8 个 ui 分片。它自己的参数契约由**单独的**
    # editgate 目标覆盖（只编 edit 的 ui 源，见下面 paramgate 之后那一块）。
    set(IMTOOL_PAGE_SOURCES ${IMTOOL_APP_SOURCES})
    list(FILTER IMTOOL_PAGE_SOURCES EXCLUDE REGEX "src/app/MainWindow\\.cpp|src/app/MainWindow\\.h|src/main\\.cpp|src/features/edit/ui/")

    # 画布滚轮缩放上下限探针：手写模拟要求「下限 = 适应窗口、上限 = 适应窗口 × 3」，
    # 证件照预览要求「下限 = 适应窗口、上限 = 填满窗口」（Cut 29）—— 这些取景**量截图量不准**
    # （放大的取景下两个方向都溢出画布被裁，包围盒饱和在画布尺寸上），只能对着
    # ImageCanvas 的算术断言。见 tools/zoomprobe.cpp 顶部用法。
    # ⚠️ Cut 29：滚轮范围是**页面构造时配在画布上**的 ⇒ 为了冻住「证件照页面确实配了」
    #    这条接线（只验裸画布验不到页面忘调），本探针复用 IMTOOL_PAGE_SOURCES 构造真
    #    IdPhotoPage（同 paramgate/savegate 口径）。
    qt_add_executable(zoomprobe tools/zoomprobe.cpp ${IMTOOL_PAGE_SOURCES})
    # ⚠️ Cut 55：⑬「标题行等高」必须**套上真样式表**才有意义 —— QSS 的 min-height /
    #    max-height 量的是**内容区**，`QPushButton[inHead]` 写 22 时图标按钮（padding 0）
    #    算出来 24、文字按钮（基础规则 padding: 2px）算出来 28。探针不套样式表的话两种
    #    按钮都只是 setFixedHeight(24) 的结果，那条坑永远验不出来（假绿）。
    #    资源挂在 exe 上（理由同上面 ImageTool 的 appicons：静态库里的 qrc 会被整段丢掉）。
    qt_add_resources(zoomprobe "apptheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(zoomprobe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(zoomprobe PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(zoomprobe)

    # 输出卡的**契约探针**：把五页输出卡的下拉条目 / 出厂默认 / 无障碍名 /
    # 每档的目录按钮文字与可用性 / 示例行文案 / 行结构原样打印出来，交给
    # docs/_outcardgate.ps1 与基线比对。这些全是「字符串与布尔」，截图看不出变化，
    # 而外部自动化脚本（docs/_outmode.ps1 等）正是按这些名字与文案定位控件的。
    # 链 imtool_ui（模块在那一层），无窗口跑（offscreen）。
    qt_add_executable(outcardprobe tools/outcardprobe.cpp)
    target_link_libraries(outcardprobe PRIVATE imtool_ui)
    imagetool_strict_warnings(outcardprobe)

    # 形状拼图离线探针：6 种形状各跑一遍，把「照片戳出形状的采样点数 / 两两重叠对数 /
    # 排布铺开度 / 形状外是否真被裁掉」变成数字。排布质量**看截图看不准** ——
    # 照片挤成一条斜带时，看着「都在形状里、也都没重叠」，只能靠铺开度这个数抓出来。
    # 见 tools/shapeprobe.cpp 顶部用法。
    qt_add_executable(shapeprobe tools/shapeprobe.cpp)
    target_link_libraries(shapeprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(shapeprobe)

    # ParamBinder 的**行为契约门禁**（架构候选 #6 安全落地的前提）：把「控件/成员 →
    # save → load → apply」的往返逻辑变成可机器验证的数字。原架构审查判定它「无门禁可验」，
    # 于是任何对 ParamBinder 接口/持久化的改动都没法机器抓回归。这里补上。
    # 链 imtool_core（AppConfig::settings 落 ini）+ Qt6::Widgets（控件需 QApplication），
    # 直接编 ParamBinder.cpp —— 它只活在 ImageTool 可执行里，没有独立的库目标。
    qt_add_executable(parambindertest tools/parambindertest.cpp
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    target_include_directories(parambindertest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(parambindertest PRIVATE imtool_core Qt6::Widgets)
    imagetool_strict_warnings(parambindertest)

    # 参数契约门禁（架构评审候选 C1）：六页「binder 键表 + collect 全字段」的确定性快照。
    # binder 表（ini 键↔控件，管持久化）与各页手写的 collect（控件→引擎字段，管运行期）
    # 是两条投影——加一个参数要同时改两处，忘改下游没有任何东西会响。本探针把两条投影
    # 冻成基线（docs/_paramgate_baseline.txt），增删键 / 漏 collect / 枚举换序 / 默认漂移
    # 都在 diff 里现形。页面装配对像素光栅化零依赖 ⇒ 探针主动钉 offscreen，完全可移植。
    # IMTOOL_PAGE_SOURCES（页面源列表，剔掉 main / MainWindow / edit 页）定义见上面 zoomprobe 处。
    qt_add_executable(paramgate tools/paramgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(paramgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(paramgate PRIVATE imtool_ui imtool_algo Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(paramgate)

    # 图像编辑页参数契约门禁（2026-10-18「图像编辑模块相应设置也要落在对应文件中」）：
    # 三段一次冻住 —— A 键表（键 = 出厂默认）、B 接线（每个绑定控件改一次都要点着落盘防抖）、
    # C 往返（apply → flushParams 写盘 → 读盘逐键比对 → 再构造第二个页面读回来）。
    # ⚠️ 不复用 IMTOOL_PAGE_SOURCES：那个列表**故意排掉** src/features/edit/ui/（见上面注释）。
    #    这里只编编辑页的 ui 源；算法层（EditSession / Inpaint / Sam / Filters …）在 imtool_algo 里。
    # ⚠️ 这是唯一会**真写盘**的门禁：main() 把 IMTOOL_ROOT 指到 <exe>/cache/editgate/，
    #    并 qunsetenv(IMTOOL_NO_SAVE)，绝不碰用户真实的 config/edit.ini。
    set(IMTOOL_EDIT_UI_SOURCES ${IMTOOL_APP_SOURCES})
    list(FILTER IMTOOL_EDIT_UI_SOURCES INCLUDE REGEX "/src/features/edit/ui/")
    # ParamBinder.cpp 只活在 ImageTool 可执行里（没有独立库目标）⇒ 同 parambindertest，直接编它。
    qt_add_executable(editgate tools/editgate.cpp ${IMTOOL_EDIT_UI_SOURCES}
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    target_include_directories(editgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(editgate PRIVATE imtool_ui imtool_algo Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(editgate)

    # 裁剪比例契约门禁：真页面文案/按钮 + 真鼠标事件验证「重新画框 → 自由」。
    qt_add_executable(cropratiogate tools/cropratiogate.cpp ${IMTOOL_EDIT_UI_SOURCES}
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    target_include_directories(cropratiogate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(cropratiogate PRIVATE imtool_ui imtool_algo Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(cropratiogate)

    # 套索选区闭合探针：真实鼠标事件序列，排查三段式各条闭合路径。
    qt_add_executable(lassoprobe tools/lassoprobe.cpp ${IMTOOL_EDIT_UI_SOURCES}
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    target_include_directories(lassoprobe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(lassoprobe PRIVATE imtool_ui imtool_algo Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(lassoprobe)

    # 编辑页「清除图片」危险按钮契约：真页面文案 + 真主题下的危险红渲染像素（离屏）。
    qt_add_executable(clearbuttongate tools/clearbuttongate.cpp ${IMTOOL_EDIT_UI_SOURCES}
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    qt_add_resources(clearbuttongate "clearbuttongateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(clearbuttongate "clearbuttongatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(clearbuttongate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(clearbuttongate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(clearbuttongate)

    # 图标贴合功能门禁：编辑页「移除」橡皮擦 + 印章页四类印章轮廓图标，真页面取 QIcon 对像素。
    qt_add_executable(iconfitgate tools/iconfitgate.cpp ${IMTOOL_EDIT_UI_SOURCES}
                      ${IMTOOL_PAGE_SOURCES} ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp)
    qt_add_resources(iconfitgate "iconfitgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(iconfitgate "iconfitgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(iconfitgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(iconfitgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(iconfitgate)

    # 「外观 · 预览」小样门禁（形状模块重构**阶段 2** 的前置，gate-first）：
    # `ShapePage::refreshPreviewCard` 里那 134 行绘制（小画布/留白/边框/4 层投影环/背景三态）
    # 是**唯一没有门禁的渲染路径** —— shapegate 的 ui/ 层只量控件几何，不碰小样像素。
    # 两层：page/* 走真页面（构造 ShapePage + paramBinder().apply 压控件 + 门禁缝 previewPixmap）
    # 锁「控件→绘制」接线；fn/* 走纯函数 renderAppearancePreview 覆盖 page 够不到的分支
    # （小样里有照片 / 背景照片已装载）。两层同参数必须同哈希。
    # 复用 IMTOOL_PAGE_SOURCES（页面只活在 ImageTool 可执行里），同 paramgate 的排除口径。
    qt_add_executable(previewgate tools/previewgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(previewgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(previewgate PRIVATE imtool_ui imtool_algo Qt6::Widgets Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(previewgate)

    # edit / idphoto 滤镜链的逐字节回归安全网：把内置滤镜 / 一键增强 / 几何变换 /
    # 色彩调整在固定输入下的像素输出固定成一串 SHA-256，交 docs/_algogate.py 与基线比对。
    # 这正是架构候选 #2 复核实操的依据——edit/idphoto 像素此前无门禁，任何改动不可机器验证；
    # 有了它，「去重/优化 edit、idphoto」才从「凭感觉」变成「可回归」。
    # 确定性纯函数（逐像素 LUT / 卷积 / 直方图 / 几何 / 平滑），无随机/时间，只链 imtool_algo。
    qt_add_executable(algogate tools/algogate.cpp)
    target_link_libraries(algogate PRIVATE imtool_algo)
    imagetool_strict_warnings(algogate)

    # 电子印章（seal）纯几何门禁：上/下弧位置角、方形章网格、极坐标、validate 拦截与
    # render 结构断言（尺寸/透明角/环与星真着墨/DPI 落盘）。印章字体是系统字体族名 ⇒
    # 渲染不跨机逐字节稳定，只断结构不做字节哈希；几何函数纯、可移植。
    qt_add_executable(sealgate tools/sealgate.cpp)
    target_link_libraries(sealgate PRIVATE imtool_algo)
    imagetool_strict_warnings(sealgate)

    # 电子印章「参数下拉不再被滚轮换项」行为门禁：构造真 SealPage，按 MainWindow 接线
    # 装全局 WheelGuard，给 7 个下拉在「有焦点 / 无焦点」两态真发 QWheelEvent ——
    # 既验当前项不变，也验滚轮真被送进参数面板的滚动区（滚动条必须动）。
    # 复用 IMTOOL_PAGE_SOURCES（页面只活在 ImageTool 可执行里），同 paramgate 口径；
    # 探针用 QTemporaryDir 借走 config/，绝不碰用户真实的 config/seal.ini。
    qt_add_executable(sealwheelgate tools/sealwheelgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(sealwheelgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sealwheelgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(sealwheelgate)

    # 电子印章参数紧凑布局门禁：真页面 + 真主题，冻「名称」参数下线、并排参数同处一行、
    # 控件不裁切、参数面板横向不出滚动条。--shot <dir> 出两页离屏图供人工核对。
    qt_add_executable(seallayoutgate tools/seallayoutgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(seallayoutgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(seallayoutgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(seallayoutgate)

    # 电子印章「印章厚度」渲染门禁：直接调 seal::render 量外环着墨带宽，冻住
    # ringWidth 真的接到了 QPen 线宽（而不是只改环半径）、外径恒定、方形章框厚度未回退。
    qt_add_executable(sealringgate tools/sealringgate.cpp)
    target_link_libraries(sealringgate PRIVATE imtool_algo)
    imagetool_strict_warnings(sealringgate)

    # 电子印章「中心图案居中」渲染门禁：量图案 alpha 包围盒的中心是否落在圆心，
    # 并用两图差异像素保证平行附文不压在图案上（图案居中后必须自动让位）。
    qt_add_executable(sealcentergate tools/sealcentergate.cpp)
    target_link_libraries(sealcentergate PRIVATE imtool_algo)
    imagetool_strict_warnings(sealcentergate)

    # 电子印章「参数有没有预览效果」门禁：逐参数改动后比对渲染像素，冻住
    # 「传到了算法层但没接画笔 / 被条件门控」这类死参数；DPI 单独验 pHYs。
    qt_add_executable(sealparamgate tools/sealparamgate.cpp)
    target_link_libraries(sealparamgate PRIVATE imtool_algo)
    imagetool_strict_warnings(sealparamgate)

    # 电子印章参数控件接线门禁：真页面里逐个改控件，验证都能触发 paramSettled，
    # 防「算法层修好了、页面里调了不重渲」（Cut 92 的线宽就是漏接）。
    qt_add_executable(sealwiregate tools/sealwiregate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(sealwiregate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sealwiregate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(sealwiregate)

    # 电子印章「做旧设置」按印章独立门禁：三印章各有独立做旧卡与 r*/s*/e* 键，
    # 改一枚不影响其余、binder 现读各读各控件。
    qt_add_executable(sealaginggate tools/sealaginggate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(sealaginggate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sealaginggate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(sealaginggate)

    # 操作区按钮「按有无图片置灰」行为门禁：构造五个有图片列表的真页面，
    # 空态全灰 → 载图点亮 → 清空回灰 → 跑批结束不复活；恒可用类按钮单独钉住。
    qt_add_executable(actiongate tools/actiongate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(actiongate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(actiongate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(actiongate)

    # 现代取色器契约门禁：冻「控件 → 颜色状态 → 渲染像素 → 模态门面」四环，
    # 末段冻「全站只走新取色器」：扫 src/ 验旧实现已删净，环境变量不再改变行为。
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg，同 rotategate）。
    qt_add_executable(colorpickergate tools/colorpickergate.cpp
        src/features/idphoto/ui/BackSetDialog.cpp)
    target_include_directories(colorpickergate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(colorpickergate PRIVATE
        IMTOOL_SRC_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/src\")
    target_link_libraries(colorpickergate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(colorpickergate)
    qt_add_resources(colorpickergate "colorpickergateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(colorpickergate "colorpickergatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # 证件照「规格设置 / 证照规格搜索」的**契约门禁**：这两个对话框是 idphoto 规格数据的
    # 唯一编辑入口，坏起来全是「截图看不出来」的东西 —— 分组框标题与字段标签、按钮文字、
    # objectName（自动化脚本与门禁按它定位）、毫米/DPI → 像素的自动换算、增/改/删/存后
    # 落盘的 ini（含 SHA-256 与往返等价）。探针跑在临时数据目录，不碰用户真实预设。
    # ⚠️ 两个对话框**只依赖 imtool_ui + imtool_algo**（不认识 IdPhotoPage），所以这里直接
    #    把它们的 .cpp 编进探针 —— 不必复用 IMTOOL_PAGE_SOURCES 拖上全部页面（省一轮全页重编）。
    #    哪天对话框反向依赖了页面，这里会先报 undefined reference，正是想要的信号。
    qt_add_executable(sizedlgate tools/sizedlgate.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/idphoto/ui/SizeDialog.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/idphoto/ui/SizeSearchDialog.cpp)
    target_include_directories(sizedlgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sizedlgate PRIVATE imtool_ui imtool_algo Qt6::Widgets)
    imagetool_strict_warnings(sizedlgate)

    # 证件照「图像增强」的门禁（Cut 4）：三段 —— ①三条曲线的**256 级**逐项表
    # （哈希只能说「变了」，逐级表能说「哪一级变了」，调色调曲线全靠它）；
    # ②runIdAdjust 像素哈希（含对话框专属字段 / 透明像素保护 / 恒等路径的别名返回）；
    # ③对话框控件契约 + 实时预览信号 + **真页面**的回写通路。
    # ⚠️ 第③段要真 IdPhotoPage 实例（Cut 3 的教训：结构门禁抓不到「接线断了」，
    #    比如「锐度 200 被页面滑杆夹成 100」这种一确定就静默丢值的事故），
    #    所以复用 IMTOOL_PAGE_SOURCES，同 paramgate/previewgate/silhouettegate 的排除口径。
    #    探针**只读不写**：页面 binder 落在真实 config/ 下，绝不 save()。
    qt_add_executable(adjustgate tools/adjustgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(adjustgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(adjustgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(adjustgate)

    # 证件照「肤色优化」的门禁（Cut 5；Cut 31 换算法）：三段 —— ①Lab 往返（±1）+ 肤色判据边界
    # + 恒等路径别名返回（无测量区 / 测量区 < 501 px）；②measureSkin（筛肤色）/
    # measureRegionMean（不筛肤色）/ applySkinCorrect 像素哈希 + 流水线 regions 空时与接入前
    # 逐字节一致；③SkinDialog 六框联动
    # （RGB↔Lab 双向）+ 标准照取样 ok 判定 + SkinRegionDialog Ok 禁用/清除
    # + **真页面**入口按钮 / bind 键 / applySkinTarget 夹取 / 区域平移。
    # ⚠️ 同 adjustgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）。
    qt_add_executable(skingate tools/skingate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(skingate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(skingate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                      Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(skingate)

    # 证件照「细节调整」的门禁（Cut 6）：五段 —— ①三算法恒等（别名返回）/ 边界
    #（strength 与半径夹取、非肤色保护、透明保留、贴边点击）/ 像素哈希；②HighlightDialog
    # 滑杆联动 + 预览=算法输出；③StainDialog 点斑编辑栈（撤销/恢复/重载）；
    # ④RubberDialog 手势级撤销 + 取色换颜料；⑤真页面 4 入口按钮 + **模态探针**
    #（点按钮必须真弹对话框 —— 接线断了打印空串）+ 烘焙回写（crop 偏移落像素）
    # + 一键磨皮接线（点按钮 → 磨皮滑杆 50）。
    # ⚠️ 同 skingate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）。
    qt_add_executable(detailgate tools/detailgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(detailgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(detailgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(detailgate)
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg；理由同 undogate 的资源挂载）
    qt_add_resources(detailgate "detailgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(detailgate "detailgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # 证件照「转黑白照片」的门禁（Cut 16，复刻 PM_Color「转黑白照片(&D)」
    # Item_RemoveColor）：两段 —— ①algo::toGrayscale 空图 / allGray 别名（零拷贝）、
    # 彩色必换、全图 R==G==B、灰度值 = qGray 加权口径（非简单平均）、alpha 保留、
    # 尺寸不变、幂等、整图哈希；②真页面 Btn_BlackWhite 入口 + 点击后 base 全灰度、
    # 裁剪框原样保留（旋转才清空重锚）+ 撤销逐字节恢复源图 + 二次点击恒等（步数不增）。
    # ⚠️ 同 detailgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）。
    qt_add_executable(bwgate tools/bwgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(bwgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(bwgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(bwgate)

    # 证件照「载图后工具启用」的门禁（Cut 38，复刻 G12）：三段 —— ①空页时 18 个处理类入口
    # 全禁用、系统设置类 4 个恒可用；②真载图（临时 PNG → 后台解码）后 18 个全启用；
    # ③移除后回落禁用 + `setUiReadyForGate()` 驱动口让状态跟随（10 道旧门禁靠它点按钮）。
    # 依据 = 原版 TFRM_MAIN 的 10 个 TSpeedButton 里 8 个 `Enabled = False`
    # （DFM_SUMMARY.txt:1749-1843），载图后才启用。
    # ⚠️ 同 bwgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；探针只读不写。
    qt_add_executable(readygate tools/readygate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(readygate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(readygate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(readygate)

    # 证件照「照片裁切」的门禁（Cut 39，复刻原版 PM_PhotoCut → 手动裁切 / TFRM_FRAMECUT）：
    # 四段 —— ①初始框规则（200 屏幕像素宽、左上 (10,10)、锁规格比例、整块在图内）；
    # ②宽图触发「每次减 10」的缩小循环（不跑 ⇒ 框溢出预览区）；③对话框契约（DFM 控件名/
    # 提示文案/缩放读数/确定默认钮/双击=accept/`cropRect()` 的 right−left+1 与按比例反算下界）；
    # ④真页面 —— 规格卡「照片裁切」下拉两项 + 模态探针验「手动裁切真弹框」+ `applyManualCrop()`
    # 落地后裁剪框逐值比对 + 撤销步增量。依据 = 反汇编 `TFrm_FrameCut.FormShow/Btn_OkClick`。
    # ⚠️ 同 readygate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；探针只读不写。
    qt_add_executable(framecutgate tools/framecutgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(framecutgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(framecutgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(framecutgate)

    # 证件照「AI复杂背景」（原版 PM_Back → Item_ComBack）的门禁：算法层真推理（u2netp 进程内
    # ONNX）+ 真页面接线（按钮/撤销/预览真跑出透明像素）+ 裁剪变化重推。推理秒级，门禁可承受。
    qt_add_executable(combackgate tools/combackgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(combackgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(combackgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                           Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(combackgate)

    # 证件照「倾斜矫正」的门禁（Cut 7）：三段 —— ①90°/180° 复用 Filters 的哈希与
    # 尺寸互换 + rotateArbitrary 0° 别名 / 角色补底 / 像素哈希 + autoDeskew 合成
    # 斜图回正角（粗细两段搜索、对称图恒 0、两次运行确定性）；②RotateDegreeDialog
    # 契约（−45..45 滑杆 / 数值框同步 / 按钮与初值 / 预览=算法输出 / ctor 夹取）；
    # ③真页面 5 入口按钮 + 模态探针 + applyRotate 重锚（crop 清空重摆、测量区清空、
    # 尺寸互换落点）+ 点按钮验接线。
    # ⚠️ 同 detailgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）。
    qt_add_executable(rotategate tools/rotategate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(rotategate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(rotategate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                      Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(rotategate)
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg；理由同 undogate 的资源挂载）
    qt_add_resources(rotategate "rotategateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(rotategate "rotategatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # 证件照「默认背景设置」的门禁（Cut 13，复刻 TFRM_BACKSET）：四段 —— ①出厂 8 项预设
    # （5 色 + 3 图，含 Delphi TColor 0x00BBGGRR → QRgb 的换算）+ 内置图名/绝对路径两条
    # 解析分支 + presetToResult/matchBackgroundPreset；②预览合成与 compositeOnColor /
    # compositeOnImage 逐像素等价 + 两种素材缺失返回空图；③BackSetDialog 契约
    # （objectName / 尺寸 / 文案 / 初选 / 点色板 / 自定色 / 自定图）；④真页面入口 +
    # applyBacksetResult 回写（纯色 / 内置图 / 缺素材不动）+ 模态探针。
    # ⚠️ 同 rotategate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）；不打印绝对路径（随构建目录变）。
    qt_add_executable(backsetgate tools/backsetgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(backsetgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(backsetgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(backsetgate)

    # 证件照「调整肩膀高低」的门禁（Cut 14，复刻 TFRM_SHOULDER）：四段 —— ①两处校验 + midY
    # 的向零截断口径 + FormShow 的标识牌摆放公式（含 est<0 回退 3/4 高）+ 估肩行；②矫正算法
    # correctShoulders（**行索引图**：每行一个纯色 ⇒ 横向平滑恒等，可直接读回「采样自哪一行」
    # 验证重映射；含越界/非法输入的夹取与空图守卫）；③ShoulderDialog 契约（objectName / 尺寸 /
    # 文案 / 初选牌子 / 三个按钮态 / tryCorrect 三场景 / undoCorrection / 点矫正的模态提示）；
    # ④真页面入口 + applyShoulderCorrect 回写（尺寸不符拒绝 / 正常烘回裁剪区）+ 模态探针。
    # ⚠️ 同 rotategate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）；不打印绝对路径（随构建目录变）。
    qt_add_executable(shouldergate tools/shouldergate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(shouldergate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(shouldergate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(shouldergate)
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg；理由同 undogate 的资源挂载）
    qt_add_resources(shouldergate "shouldergateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(shouldergate "shouldergatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # 证件照「智能背景替换」的门禁（Cut 15，复刻 TFRM_BACK）：四段 —— ①纯算法：
    # 滚轮半径夹取 [2,100]（复刻 FormMouseWheelUp/Down 的 Min(100,·)/Max(2,·)）、
    # 两级笔画蒙版（涂抹 0xFF / 清除 0x80，**按级优先、与先后无关**）、处理步的孤点清理、
    # 蒙版→alpha 抠图、最近邻放大 1..4；②合成（与 compositeOnColor/compositeOnImage 逐像素
    # 等价 + 素材缺失返回空图）；③BackEditDialog 契约（objectName / 文案 / 出厂按钮态 /
    # 两种笔画 / 撤销恢复重载 / tryRun 空笔画拒绝 / 切页 / 色板与自定入口）；④真页面入口 +
    # applyBackEditResult 回写（尺寸不符拒绝 / 正常烘回裁剪区）+ 模态探针。
    # ⚠️ 同 shouldergate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()）；不打印绝对路径（随构建目录变）。
    qt_add_executable(backeditgate tools/backeditgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(backeditgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(backeditgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(backeditgate)

    # 证件照「排版打印」的门禁（Cut 8）：六段 —— ①PrintStore 往返（temp dir 隔离：
    # 自建纸/设置集、同名覆盖、删除、坏行跳过）；②PrintTypeDialog 契约；③PressSetDialog
    # 增/改/删内存工作表 + 落盘往返；④PrintSetupDialog 契约（890 宽、Btn_Ok=dirty、
    # CB_Code 门控、控件↔params() 映射、空列表按钮态、Btn_New 模态接线）；
    # ⑤layoutSheet 像素行为（横纵间距独立、起始 vs 居中、Code39 公式、条码三位置
    # 落区互斥、codeOn 开关、底版透出、空白底版）；⑥真页面 bind 键 + sheetParams
    # 往返 + 行列钳制 + 三入口模态接线 + 拒绝后只读。
    # ⚠️ 同 detailgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针**只读不写**（绝不 save()；会落盘的路径走 temp dir 或被 reject）。
    qt_add_executable(sheetgate tools/sheetgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(sheetgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(sheetgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(sheetgate)
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg；理由同 undogate 的资源挂载）
    qt_add_resources(sheetgate "sheetgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(sheetgate "sheetgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # 证件照「保存成品 + 大小上限自适应压缩」的门禁（Cut 9；Cut 27 删对话框后收窄为四段）：
    # ①algo：sizeLimitKb（仓库大小限制原文→上限）+ encodeQualityForLimit（二分降质）；
    # ②页面静态缝 saveTargetPath（同名 _2/_3 避让）；③真页面：质量滑杆 1..100
    # （apply 30 必须读回 30）+ 规格自带大小上限读值；④保存行为等价（载图后真调 onSave：
    # 成品落输出目录直下不建日期子目录、同名 _2 避让、规格上限降质落盘 ≤ 上限）。
    # ⚠️ Cut 27：TFRM_FILESAVE 对话框与其 5 个设置已彻底删除（与卡片「方式/后缀/目录/质量」
    #    重复）⇒ 原 C 段对话框契约、原 D 段「设置」入口 + 模态探针、原 B/E 段
    #    resolveSaveDir / path·overwrite / effectiveSaveLimitKb 三处断言均删。
    # ⚠️ 同 detailgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针只落 temp dir（绝不 save() 配置）。
    qt_add_executable(savegate tools/savegate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(savegate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(savegate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(savegate)

    # clothgate（服装替换 TFRM_CLOTH）的等价性安全网：①内建 .cloth 线格式（zlib 包 PNG，
    # 标记 = 第 0 行前 6 个像素 alpha 大端组合成 W1/W2/W3，读完清零）在 20 个真素材上逐条
    # 冻结；②自定义 PNG 装载路径（压白底 + alpha 掩膜 → notchTop 扫全行 → 裁到 600 宽 →
    # 掩膜二值化 → 扫描行 mask[40] 状态机求 W1/W2 → 自顶向下左右扫求 W3）；③放置（脖子横线
    # 对齐 + 缩放 ratio + 位移）与合成（out=(base*(255-a)+cloth*a)/255，a∈{0,1}）的像素级
    # 不变式；④6 微调（ZoomOut/Up/Left 有下限 10，ZoomIn/Down/Right 无上限 —— 反直觉但已逐条
    # 复核 0x433D68=min）；⑤ClothDialog 契约（15 格 / 4 Tab / 4 风格 / 6 微调 / Btn_Ok 初始禁用）
    # + 画线后 dirty/result；⑥IdPhotoPage 入口 Btn_Cloth 模态探针。
    # ⚠️ 同 savegate：要真 IdPhotoPage / ClothDialog 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针只读不写（绝不 save() 配置），素材根走 AppConfig::dataDir()/idphoto 避免 mkpath 写盘。
    qt_add_executable(clothgate tools/clothgate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(clothgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(clothgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(clothgate)
    # --shot 分支要真样式（Theme::apply 从 qrc 读 style.qss/svg；理由同 undogate 的资源挂载）
    qt_add_resources(clothgate "clothgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(clothgate "clothgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # undogate（撤销 / 恢复，复刻 TFRM_MAIN 的 Item_Undo / Item_Redo）的等价性安全网：
    # ①ui::UndoStack 栈语义（空栈游标 -1 / 越界不动游标 / 回退后推新步截断 redo 尾 /
    #  sameAs 相同状态不占位**且不截尾** / 字节预算从最旧丢且至少留 kMinKeep）；
    # ②ui::PageSnapshot（isEmpty / sameAs 不含 label / bytes）；
    # ③真页面接线（Btn_Undo/Btn_Redo + Ctrl+Z/Ctrl+R 两条 QShortcut + 载图落基准步 +
    #  参数类动作与图像类动作各记一步 + 撤销回写参数与像素 + 撤销后新动作截断 redo +
    #  换图清栈）；
    # ④提交点普查：直接读 IdPhotoPage.cpp 源码，把 pushUndo 标签表按**文件序**打出来
    #  —— 漏接一个动作 = 少一行，顺序变了也显形（编译不报的那类静默回归）。
    # ⚠️ 同 clothgate：要真 IdPhotoPage 实例 ⇒ 复用 IMTOOL_PAGE_SOURCES；
    #    探针只读不写（绝不 save() 配置），临时 PNG 走 temp dir。
    qt_add_executable(undogate tools/undogate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(undogate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(undogate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(undogate)
    # 布局体检要**真样式**：Theme::apply 从 qrc 读 style.qss、Theme::icon 从 qrc 读 svg。
    # 资源只挂在 ImageTool 上（见上面的说明：静态库里的 qrc 会被链接器整段丢掉）
    # ⇒ 这里照样挂一份。少了它量到的是「无样式」的 sizeHint，与真机不符，
    # 而且 buildStyleSheet 会打一条 missing 警告污染基线。
    qt_add_resources(undogate "undogateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(undogate "undogatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")

    # hwsim（手写模拟）的逐字节回归安全网：seed 钉非 0（HwSim.cpp:449 用 mt19937_64 播种）
    # ⇒ 完全可复现；把手写链的像素输出固定成 SHA-256，交 docs/_hwsimgate.py 与基线比对。
    # 依赖本机字体光栅化（同 shapegate）；最后一个功能模块就此有行为门禁。
    qt_add_executable(hwsimgate tools/hwsimgate.cpp)
    target_link_libraries(hwsimgate PRIVATE imtool_algo)
    imagetool_strict_warnings(hwsimgate)

    # 笔迹深浅随机变化：0% 恒等旧落墨路径、每笔一色、站点 alpha 下限、种子确定性、
    # 只改颜色不改笔画几何（站点 inkJitter / inkVar 的同名参数）。
    qt_add_executable(inkjittergate tools/inkjittergate.cpp)
    target_link_libraries(inkjittergate PRIVATE imtool_algo)
    imagetool_strict_warnings(inkjittergate)

    # 真页面复核新增参数的接线与持久化：改值触发 paramSettled、写进 ini、重建页面读回。
    qt_add_executable(inkwiregate tools/inkwiregate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(inkwiregate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(inkwiregate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(inkwiregate)

    # 手写「墨色」色块与证件照「背景」卡色块同尺寸/同 QSS/同渲染像素：真页面 + 真实主题离屏渲染。
    qt_add_executable(swatchcardgate tools/swatchcardgate.cpp ${IMTOOL_PAGE_SOURCES})
    qt_add_resources(swatchcardgate "swatchcardgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(swatchcardgate "swatchcardgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(swatchcardgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(swatchcardgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(swatchcardgate)

    # 边距框数字容量门禁：冻外框宽、文字可用宽、单位不压数字，真页面 + 主题离屏渲染。
    qt_add_executable(marginwidthgate tools/marginwidthgate.cpp ${IMTOOL_PAGE_SOURCES})
    qt_add_resources(marginwidthgate "marginwidthgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(marginwidthgate "marginwidthgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(marginwidthgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(marginwidthgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(marginwidthgate)

    # 形状拼图左右互换 + 侧栏模块顺序：要构造 MainWindow 量导航按钮的 y 次序，
    # 所以连 app 层与 edit 页 TU 一起编（IMTOOL_PAGE_SOURCES 排掉了这两处）。
    set(IMTOOL_LAYOUT_SOURCES ${IMTOOL_APP_SOURCES})
    list(FILTER IMTOOL_LAYOUT_SOURCES EXCLUDE REGEX "src/main\\.cpp")
    qt_add_executable(layoutgate tools/layoutgate.cpp ${IMTOOL_LAYOUT_SOURCES})
    qt_add_resources(layoutgate "layoutgateicons"
        PREFIX "/icons"
        BASE "${IMTOOL_ICON_DIR}"
        FILES ${ICON_FILES})
    qt_add_resources(layoutgate "layoutgatetheme"
        PREFIX "/theme"
        BASE "${IMTOOL_THEME_DIR}"
        FILES "${IMTOOL_THEME_DIR}/style.qss")
    target_include_directories(layoutgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(layoutgate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(layoutgate)

    # compress（批量压缩）的逐字节回归安全网：此前误判「有编码器版本依赖、不可门禁」，
    # 实际 compressForPreview = prepareForFormat → encodeToBytes → **解码**，哈希的是**解码后
    # 的像素**：有损压缩的块效应/量化色带全在这一步定型，且对编码器实现版本不敏感
    # （版本差异几乎不动像素），同时能抓缩放算法 / 调色板量化 / 质量映射 / 尺寸模式回归。
    # ⚠️ JPEG/PNG 编解码走 Qt 原生路径的 qjpeg/qpng 插件，WebP 走静态 libwebp
    # 编码 + Qt 解码（Qt 无 WebP 插件 ⇒ WebP 预览恒为 null 是冻结下来的既有行为）。
    qt_add_executable(compressgate tools/compressgate.cpp)
    target_link_libraries(compressgate PRIVATE imtool_algo)
    imagetool_strict_warnings(compressgate)

    # superres 四条 ONNX 管线的逐字节回归安全网：先决实验已证同模型+同输入+同执行提供者
    # 下输出逐位确定（srmodes 两遍 25 张图逐字节同，Onnx.cpp:145 intra-op 钉 1 线程）。
    # ⚠️ 本机回归网：models/ 被 .gitignore（按 checksums.sha256 可重建）、dll 与 exe 同目录、
    #    DML(GPU) 与 CPU 输出不同 ⇒ 基线钉 dml，无 GPU 即 SKIP；运行库/模型/样本缺失同样 SKIP。
    qt_add_executable(superresgate tools/superresgate.cpp)
    target_link_libraries(superresgate PRIVATE imtool_algo)
    imagetool_strict_warnings(superresgate)

    # 「推理设备」选择策略的纯函数门禁（2026-10-27）：原先 DML 的 device_id 写死成 0，
    # 双显卡机器上 0 号是核显 ⇒「选了 GPU」实际跑核显、独显从没被用过，而出图照旧、看不出来。
    # 这层冻「推荐哪块 / 设备串怎么解析 / 候选顺序 / 显示名」，与硬件无关（b/ 段只打印不冻）。
    qt_add_executable(srgpugate tools/srgpugate.cpp)
    target_link_libraries(srgpugate PRIVATE imtool_algo)
    imagetool_strict_warnings(srgpugate)

    # LaMa DirectML 可行性探针：验证 rank-5 MatMul 改写模型能否在项目自带 ORT(DML) 上建会话+推理。
    qt_add_executable(lamadmlprobe tools/lamadmlprobe.cpp)
    target_link_libraries(lamadmlprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(lamadmlprobe)

    # 漫画模型 DML 探针：CPU/DML 建会话+推理对比（模型是动态尺寸，输出名 inpainted）。
    qt_add_executable(mangadmlprobe tools/mangadmlprobe.cpp)
    target_link_libraries(mangadmlprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(mangadmlprobe)

    # AOT-GAN 大洞人脸伪影探针：单遍/二遍/不同掩码尺寸落盘对比。
    qt_add_executable(aotprobe tools/aotprobe.cpp)
    target_link_libraries(aotprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(aotprobe)

    # 任意图片 + 矩形选区跑 AOT 修补，落盘选区标注/结果/前后对比（手工目检用）。
    qt_add_executable(usercase tools/usercase.cpp)
    target_link_libraries(usercase PRIVATE imtool_algo)
    imagetool_strict_warnings(usercase)

    # 辅助洞自适应距离实验：主洞 + 真实远处辅助洞，扫描距离看 AOT 修复质量。
    qt_add_executable(auxdistprobe tools/auxdistprobe.cpp)
    target_link_libraries(auxdistprobe PRIVATE imtool_algo)
    imagetool_strict_warnings(auxdistprobe)

    # mosaic（马赛克拼图）的逐字节回归安全网：补上最后一个没有常驻门禁的功能模块
    # （候选 #3 拆分时只做过一次性双跑比对）。可门禁的依据：无字体/ONNX/网络依赖（完全
    # 可移植）；buildMosaic 唯一随机源是 QRandomGenerator(params.seed)（默认 20261003 固定，
    # MosaicBuild.cpp:556/915），素材库并行解码后按文件名排序 ⇒ 顺序确定。覆盖名称表 /
    # 尺寸算术 / mosaicInfo / 31 样式格子规划 / ½¼ 种子细分 / 蒙板解析 / 端到端生成 ×6。
    qt_add_executable(mosaicgate tools/mosaicgate.cpp)
    target_link_libraries(mosaicgate PRIVATE imtool_algo)
    imagetool_strict_warnings(mosaicgate)

    # mosaic「输出命名与分割几何」门禁（阶段 5 M1 的**前置**，gate-first）：
    # MosaicPage.cpp 里的命名策略（同名不覆盖、`_2.._999` 追加、分割片 `_RRxCC`、
    # 蒙板 `_蒙板`、镶元子目录/清单名）与分割行列推导（3 口径 + 单值按成品宽高比推算 +
    # 钳位 [1,200]）抽成 algo::mosaic{OutputPath,SplitGrid,SplitPieceName,…} **纯函数**
    # （`exists` 以谓词注入 ⇒ 文件系统不参与判定）。本探针带**硬编码期望值**自检，
    # 抽错当场 exit 1，不会静默冻进基线。只链 imtool_algo ⇒ 完全可移植。
    qt_add_executable(mosaicnamegate tools/mosaicnamegate.cpp)
    target_link_libraries(mosaicnamegate PRIVATE imtool_algo)
    imagetool_strict_warnings(mosaicnamegate)

    # 马赛克「信息面板」的门禁（阶段 5 · M2）：把 MosaicPage.cpp 的 fmtLen / updateInfo
    # 抽成 algo::mosaicFmtLen / mosaicOrientationCounts / mosaicInfoHtml **纯字符串函数**
    # （无控件、无文件系统；文案走 QCoreApplication::translate("MosaicPage", …)，
    #  没装 .qm 时原样返回中文原文 ⇒ 输出确定、跨机可移植）。
    # 本探针**整串比对**两张 HTML 表格（硬编码期望值），arg 顺序错一位当场 exit 1。
    # 只链 imtool_algo ⇒ 完全可移植。
    qt_add_executable(mosaicinfogate tools/mosaicinfogate.cpp)
    target_link_libraries(mosaicinfogate PRIVATE imtool_algo)
    imagetool_strict_warnings(mosaicinfogate)

    # 马赛克「参数预设」存储层的门禁（阶段 5 · M3）：把 MosaicPage.cpp 的预设命名、
    # 出厂预设**列出顺序表**、下拉拼装顺序、`[preset]` 组读写与「缺项回退默认」的合并
    # 抽成 algo::mosaicPreset*（纯函数 + 纯 QSettings I/O）。本探针带**硬编码期望值**
    # 自检，写读回环用 QTemporaryDir 造自己的目录（夹具里的目录一律写成已是绝对路径的
    # `D:/u` 形式，否则 QDir::absoluteFilePath() 会把 CWD 拼进去、基线不可移植）。
    # 只链 imtool_algo ⇒ 完全可移植。
    qt_add_executable(mosaicpresetgate tools/mosaicpresetgate.cpp)
    target_link_libraries(mosaicpresetgate PRIVATE imtool_algo)
    imagetool_strict_warnings(mosaicpresetgate)

    # 马赛克「蒙板」纯逻辑层的门禁（阶段 5 · M4）：把 MosaicPage.cpp 的蒙板尺寸分析
    # （色块数 + 最大色块）、两条缓存判据（按路径重读 / 按画布尺寸重算）、以及蒙板按钮的
    # 文案+提示组装抽成 algo::mosaicMask*。按钮文案跟着搬。
    # 夹具用**合成蒙板图**（白底 + 若干纯色方块）造确定性区域数，不碰磁盘。
    # 只链 imtool_algo ⇒ 完全可移植。
    qt_add_executable(mosaicmaskgate tools/mosaicmaskgate.cpp)
    target_link_libraries(mosaicmaskgate PRIVATE imtool_algo)
    imagetool_strict_warnings(mosaicmaskgate)

    # 手写模拟「素材路径解析」层的门禁（阶段 6 · H1）：把 HwSimPage.cpp 的 assetPath
    # （<素材根>/<子目录>[/<文件名>]）、resolveAssetPath（相对路径按素材根解析）、
    # portableAssetPath（与上互逆）与四个子目录名抽成 hwsim::hwsim*（纯字符串运算）。
    # 素材根以参数注入 ⇒ 算法层不 include AppConfig；夹具全用已是绝对路径的 D:/u/... 形式。
    # 只链 imtool_algo ⇒ 完全可移植。
    qt_add_executable(hwsimpathgate tools/hwsimpathgate.cpp)
    target_link_libraries(hwsimpathgate PRIVATE imtool_algo)
    imagetool_strict_warnings(hwsimpathgate)

    # 派生提示文案（横版/竖版两张模板 + 下拉 tooltip）搬进 hwsim::hwsim* 后的行为门禁。
    # 纯文本组装，不做任何文字光栅化（validate 只查 family().isEmpty() 与尺寸）⇒ 与机器无关。
    qt_add_executable(hwsimhintgate tools/hwsimhintgate.cpp)
    target_link_libraries(hwsimhintgate PRIVATE imtool_algo)
    imagetool_strict_warnings(hwsimhintgate)

    # 参数预设 18 行格式（序表 / 解析 / 序列化 / 回环 / 列表装配）搬进 hwsim::hwsim* 后的行为门禁。
    # 纯变换：不碰磁盘（读写留页面）、不碰控件；canon 带 QVariant 类型名 ⇒ 连 toInt/toDouble 分流都能验。
    qt_add_executable(hwsimprestgate tools/hwsimprestgate.cpp)
    target_link_libraries(hwsimprestgate PRIVATE imtool_algo)
    imagetool_strict_warnings(hwsimprestgate)

    # 墨色反查 + 排版方向映射（两个小控制器的状态计算）搬进 hwsim::hwsim* 后的行为门禁。
    # 纯状态计算：不碰控件、不弹对话框。
    qt_add_executable(hwsimctlgate tools/hwsimctlgate.cpp)
    target_link_libraries(hwsimctlgate PRIVATE imtool_algo)
    imagetool_strict_warnings(hwsimctlgate)

    # 「后台任务句柄」ui::BackgroundJob<T> 的门禁（架构评审候选 C6 的**前置**）。
    # C6 报的是马赛克/形状/手写三页各自手写同一段「迟到的 finished」守卫 + 取消协议；
    # 按本项目一贯的 gate-first 顺序，先把句柄的语义变成机器判据，再谈页面迁移。
    # 纯 Qt6::Core + Qt6::Concurrent（QFuture/QFutureWatcher/QtConcurrent::run），无 GUI/网络/文件。
    qt_add_executable(jobgatetest tools/jobgatetest.cpp)
    target_include_directories(jobgatetest PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(jobgatetest PRIVATE Qt6::Core Qt6::Concurrent)
    imagetool_strict_warnings(jobgatetest)

    # 形状「渲染口径」门禁（形状模块重构**阶段 1** 的前置，gate-first）：
    # 从前引擎 renderCollage 与界面 ShapePage::renderAnimFrame 各写一遍「阴影+边框+本体」的
    # 绘制与参数换算（差异只有「回放只画 1 层阴影」这一处、靠注释维持）。这条渲染路径是
    # **唯一没有门禁**的：shapegate 的引擎层只到 renderCollage 的成品 PNG，动画帧走界面、无判据。
    # 收敛成 shapecollage::drawPhoto / renderFrame 后，本探针把它冻成确定性哈希，并用一段
    # 「迁移前界面算法」作黄金参照做逐字节 equiv 对照 —— 证明这次搬迁**行为未变**。
    # 纯 Qt Gui（QImage+QPainter），无字体/ONNX/网络/文件 ⇒ 完全可移植（离屏即可）。
    qt_add_executable(shapedrawgate tools/shapedrawgate.cpp)
    target_include_directories(shapedrawgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(shapedrawgate PRIVATE imtool_algo Qt6::Gui)
    imagetool_strict_warnings(shapedrawgate)

    # 「观赏布局动画」回放状态机门禁（形状模块重构**阶段 2 ③** 的前置，gate-first）：
    # 把「边算边播 / 算完再放 / 取消 / 落成品 / busy 归属 / 节拍公式」这套编排冻成确定性
    # 序列 —— shapedrawgate 只覆盖引擎的单帧渲染，不覆盖编排。抽类之前先立判据。
    # 机件（shapeui::ShapeAnimPlayback）活在 features/shape/ui/（只进 ImageTool 可执行、
    # 不在库目标里）⇒ 直接把它那一个 .cpp + 头一起编进本 target（AUTOMOC 给头生成 moc）。
    # 探针用幻影 Hooks + 幻影时钟、不跑事件循环 ⇒ 纯 Qt Gui、无字体/ONNX/网络/真实文件。
    qt_add_executable(animgate tools/animgate.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeAnimPlayback.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeAnimPlayback.h)
    target_include_directories(animgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(animgate PRIVATE imtool_algo Qt6::Gui)
    imagetool_strict_warnings(animgate)

    # 「外部资源」机件门禁（形状模块重构**阶段 2 ③-c** 的前置，gate-first）：
    # 「取色 / 选图 / 选字体」的变更入口从前是三条手抄同一串尾巴（刷色块 + 重画小样 + 存盘 /
    # 重算自动项）的 picker —— 漏抄一句没有任何东西会响（_shapegate 的 ui/ 层只量几何，
    # previewgate 只比小样像素）。抽成 shapeui::ShapeAssets 前先把「工厂默认 + ini 键表 +
    # setter→Hooks 归属 + 钩子内可见的新值 + 静默口径」冻成确定性哈希。
    # 机件同样活在 features/shape/ui/ ⇒ 直接编它的 .cpp + 头（AUTOMOC 给头生成 moc）；
    # ParamBinder 在 src/app/（ImageTool 可执行域，无库目标）⇒ 连 ParamBinder.cpp 一起编。
    # ⚠️ 探针只用到内存态接口（不碰 load/save ⇒ 不读 config/*.ini）⇒ 完全可移植。
    # ParamBinder.cpp 头文件带 QCheckBox/QComboBox/QMessageBox ⇒ 得链 Widgets；
    # 但探针一个控件都不建（只 QCoreApplication）⇒ 仍然不需要 GUI 事件循环。
    qt_add_executable(assetsgate tools/assetsgate.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeAssets.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeAssets.h
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.cpp
                      ${CMAKE_SOURCE_DIR}/src/app/ParamBinder.h)
    target_include_directories(assetsgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(assetsgate PRIVATE imtool_algo Qt6::Core Qt6::Widgets)
    imagetool_strict_warnings(assetsgate)

    # 「形状剪影」门禁：`ShapePage::withSilhouette` 是形状模块**最后一处没有门禁的像素路径**
    # —— 引擎不实现剪影（Params::shapeSilhouette 头注写明「只影响预览」），animgate 只覆盖
    # 回放里那份（另一套算法：掩膜→alpha→8% 不透明度画在背景上），previewgate 只比小样。
    # 约 70 行「重造背景层 → 逐像素比对（容差 8）→ 只压背景像素」改坏了没有任何东西会响。
    # 门禁缝 = `ShapePage::previewSilhouette(base, mask)`（掩膜外部注入：resultMask_ 只有
    # 真跑过一次「创建拼贴」才填，探针造不出来）；控件状态经 `paramBinder().apply()` 压。
    # 复用 IMTOOL_PAGE_SOURCES（页面只活在 ImageTool 可执行里），同 paramgate/previewgate。
    qt_add_executable(silhouettegate tools/silhouettegate.cpp ${IMTOOL_PAGE_SOURCES})
    target_include_directories(silhouettegate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(silhouettegate PRIVATE imtool_ui imtool_algo Qt6::Widgets
                          Qt6::Concurrent Qt6::Svg Qt6::PrintSupport)
    imagetool_strict_warnings(silhouettegate)

    # 「编辑」门禁：形状拼图逐子图编辑的机件（shapeui::ShapeTileEditor）是纯状态 + 纯函数，
    # 命中/拖动/旋转/缩放/渲染口径在这里冻成确定性断言（tools/tileeditgate.cpp 自断言，
    # 无基线比对）。机件不认识控件 ⇒ 只带它自己 + imtool_algo（renderCollage / drawPhoto），
    # QGuiApplication 起离屏环境即可。
    qt_add_executable(tileeditgate tools/tileeditgate.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeTileEditor.cpp
                      ${CMAKE_SOURCE_DIR}/src/features/shape/ui/ShapeTileEditor.h)
    target_include_directories(tileeditgate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(tileeditgate PRIVATE imtool_algo Qt6::Gui)
    imagetool_strict_warnings(tileeditgate)
endif()

if(WIN32)
    target_link_libraries(ImageTool PRIVATE user32 dwmapi)
    target_compile_definitions(ImageTool PRIVATE UNICODE _UNICODE)

    # 本机直接运行 build/ImageTool.exe 需要 Qt 运行库同目录，每次链接后补齐。
    # ⚠️ 漏拷某个 DLL 会让进程「卡在加载器」：进程活着、CPU≈0、但永远没有窗口
    #    （历史上漏过 Qt6PrintSupport.dll；后来真正开始调用 QtConcurrent 时又漏了
    #    Qt6Concurrent.dll —— 链接了却没引用符号时，链接器不会写进导入表，所以能跑，
    #    一旦真的调用就会在启动时缺 DLL）。这里一次性把全部 Qt 运行库都拷过去。
    add_custom_command(TARGET ImageTool POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/bin/onnxruntime.dll"
                "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/bin/onnxruntime_cpu.dll"
                "${CMAKE_SOURCE_DIR}/third_party/onnxruntime/bin/DirectML.dll"
                "$<TARGET_FILE_DIR:ImageTool>"
        VERBATIM)

    add_custom_command(TARGET ImageTool POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:Qt6::Core>"
                "$<TARGET_FILE:Qt6::Gui>"
                "$<TARGET_FILE:Qt6::Widgets>"
                "$<TARGET_FILE:Qt6::Concurrent>"
                "$<TARGET_FILE:Qt6::Svg>"
                "$<TARGET_FILE:Qt6::PrintSupport>"
                "$<TARGET_FILE_DIR:ImageTool>"
        VERBATIM)

    # Qt 插件同理：build/ 里没有 platforms/qwindows.dll 时双击 exe 会直接弹
    # "This application failed to start because no Qt platform plugin could be initialized."
    # （windeployqt 本可一次到位，但它要拉 qtpaths 子进程、本机沙箱会掐管道，故按目录手拷；
    #   imageformats 管 JPG/GIF/ICO/SVG 解码，styles/iconengines 管原生外观。）
    set(IMTOOL_QT_PLUGINS_DIR "${Qt6_DIR}/../../../plugins")
    foreach(_plug platforms imageformats styles iconengines)
        add_custom_command(TARGET ImageTool POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                    "${IMTOOL_QT_PLUGINS_DIR}/${_plug}"
                    "$<TARGET_FILE_DIR:ImageTool>/plugins/${_plug}"
            VERBATIM)
    endforeach()


    # 随软件分发的只读素材（手写字体 / 纸张底图 / presets/system 出厂预设）→ <exe>/data/<模块>。
    # 只拷 resources/ 下的一级子目录，跳过 IMTOOL_RESOURCE_BUILD_ONLY 里那两类构建期输入 ——
    # 否则 icons/、theme/ 两类构建期输入会被打进分发包，而运行时根本不看它们。
    # 拷进 data/ 只新增与覆盖同名素材，不动用户自己写的东西（presets/user、config、cache、output）。
    # copy_directory 内部按「大小 + 时间戳」跳过未变化的文件，首次之后基本是空操作。
    # ⚠️ resources/ 的一级只放目录：散文件不在下面的枚举里，不会被同步。
    if(EXISTS "${CMAKE_SOURCE_DIR}/resources")
        file(GLOB IMTOOL_RESOURCE_DIRS RELATIVE "${CMAKE_SOURCE_DIR}/resources"
            CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/resources/*")
        set(IMTOOL_RESOURCE_SYNC_CMDS)
        foreach(_dir IN LISTS IMTOOL_RESOURCE_DIRS)
            if(_dir IN_LIST IMTOOL_RESOURCE_BUILD_ONLY
               OR NOT IS_DIRECTORY "${CMAKE_SOURCE_DIR}/resources/${_dir}")
                continue()
            endif()
            list(APPEND IMTOOL_RESOURCE_SYNC_CMDS
                COMMAND ${CMAKE_COMMAND} -E copy_directory
                        "${CMAKE_SOURCE_DIR}/resources/${_dir}"
                        "$<TARGET_FILE_DIR:ImageTool>/data/${_dir}")
        endforeach()
        if(IMTOOL_RESOURCE_SYNC_CMDS)
            add_custom_command(TARGET ImageTool POST_BUILD
                ${IMTOOL_RESOURCE_SYNC_CMDS}
                COMMENT "同步 resources/（手写字体、纸张底图、出厂预设 → data/）"
                VERBATIM)
        endif()
    endif()
endif()

