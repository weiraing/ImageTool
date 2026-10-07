cmake_minimum_required(VERSION 3.22)

project(ImageTool VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Concurrent Svg PrintSupport LinguistTools)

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
target_link_libraries(imtool_algo PUBLIC imtool_core Qt6::Concurrent)
# PrintSupport：UiUtils 的 printImageCentered（居中打印一张图，原本文档漂白/证件照各写一份）
target_link_libraries(imtool_ui PUBLIC imtool_core Qt6::Widgets Qt6::Svg Qt6::PrintSupport)

qt_add_executable(ImageTool WIN32 ${IMTOOL_APP_SOURCES})

# resources/ 是仓库里所有资源的根，一级只放目录，分两类，命运完全不同：
#   · 运行时素材（hwsim/ mosaic/ …）—— 整目录拷进 <exe>/data/<模块>，软件运行时读它
#   · 构建期输入（icons/ strings/）—— 编进 exe 或编成 .qm 就完事，分发目录里不该有原件
# 所以「哪些子目录只服务于构建」在这里说一次，下面三处（图标资源 / 翻译 / 素材同步）都引用它。
# ⚠️ 仓库里 resources/<模块>/ 的层级与 <exe>/data/<模块>/ 一一对应（预设两档放
#    presets/system 与 presets/user 下，目录名一律用英文），同步才可能是一条无脑的 copy_directory。
set(IMTOOL_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons")
set(IMTOOL_STRINGS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/strings")
set(IMTOOL_THEME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/resources/theme")
set(IMTOOL_RESOURCE_BUILD_ONLY icons strings theme)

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

# ---------------------------------------------------------------- 多语言（resources/strings/）
#
# 中文是源语言：源码里 tr("…") 的原文就是中文，不装翻译器时界面即中文。
#
# 词条清单就是 resources/strings/imtool_<语言>.ts —— Qt 自己的翻译源格式（XML），仓库里那份是
# 唯一真源，不再有中间的 ini 或「构建时生成 .ts」这一步。
#   <source>      界面上的中文原文（Qt 靠它查表，改了就和代码对不上）
#   <translation> 译文；空着且带 type="unfinished" 时界面回落成中文原文
#   <location>    源码文件 + 行号 —— Qt Linguist / CLion 的 Qt Language Support
#                 里双击词条就能跳到写它的那一行，这是自造清单格式给不了的
# lrelease 直接吃 .ts，编成 <exe>/i18n/imtool_<语言>.qm 供运行时加载（见 src/app/Language.h）。
#
#   改了界面文字 → python tools/strings.py sync   （新词条入位、<location> 刷新、失效的删掉）
#   填译文       → Linguist 打开 .ts 翻，或直接改 <translation> 里的文字
#   编译翻译     → 跟着 ImageTool 自动做（i18n_qm 目标）
#
# 为什么不用 lupdate 维护它：lupdate 靠解析 C++ 抽词条，相邻字面量拼接、宏里的
# QT_TRANSLATE_NOOP、跨行调用它都容易漏或拆错；tools/strings.py 用同一套词法自己扫，
# 而且只动该动的（旧条目顺序和译文原样保留），lupdate 会把整份文件重排。
# 忘了跑 sync 也不会白屏：查不到译文的那条照常显示中文原文。
file(GLOB TS_FILES CONFIGURE_DEPENDS "${IMTOOL_STRINGS_DIR}/imtool_*.ts")

if(TS_FILES)
    qt_add_lrelease(TS_FILES ${TS_FILES} LRELEASE_TARGET i18n_qm
                    QM_FILES_OUTPUT_VARIABLE QM_FILES)
    add_dependencies(ImageTool i18n_qm)
    # 同步到运行时目录挂在 i18n_qm 上，不挂在 ImageTool 上：
    # add_dependencies 给的是 order-only 依赖，只改 .qm 不会让 exe 重新链接，
    # 挂在 POST_BUILD 上的话「只改译文不碰代码」的那次构建就把新 .qm 留在 build/ 里了。
    add_custom_command(TARGET i18n_qm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ImageTool>/i18n"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${QM_FILES} "$<TARGET_FILE_DIR:ImageTool>/i18n/"
        COMMENT "同步 i18n/（翻译 .qm）"
        VERBATIM)
endif()

if(BUILD_CORE_TEST)
    # 离线工具只链 core + algo：链不到界面层，所以算法层哪天不小心摸到 QWidget
    # 会立刻在这里报错，而不是等 code review 发现。
    qt_add_executable(coretest tools/coretest.cpp)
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

    # 随软件分发的只读素材（手写字体 / 纸张底图 / presets/system 出厂预设）→ <exe>/data/<模块>。
    # 只拷 resources/ 下的一级子目录，跳过 IMTOOL_RESOURCE_BUILD_ONLY 里那两类构建期输入 ——
    # 否则 66 个 .svg 和 200 多 KB 的 .ts 会被打进分发包，而运行时根本不看它们。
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
