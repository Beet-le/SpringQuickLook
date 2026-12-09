cmake_minimum_required(VERSION 3.21)
project(SpringQuickLookQt VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets Network Xml Svg SvgWidgets)

set(SOURCES
    src/main.cpp
    src/app/Settings.cpp
    src/app/Translation.cpp
    src/app/SingleInstance.cpp
    src/app/NativeSelection.cpp
    src/app/KeyboardHook.cpp
    src/app/AutoStartup.cpp
    src/app/TrayIcon.cpp
    src/app/TelemetryService.cpp
    src/app/Updater.cpp
    src/app/WindowManager.cpp
    src/ui/PreviewWindow.cpp
    src/ui/TitleBar.cpp
    src/ui/BusyIndicator.cpp
    src/viewers/ViewerRegistry.cpp
    src/viewers/CodeHighlighter.h
    src/viewers/CodeHighlighter.cpp
    src/viewers/InfoPanelViewer.cpp
    src/viewers/TextViewer.cpp
    src/viewers/ImageViewer.cpp
    src/viewers/ApngDecoder.cpp
    src/viewers/PdfViewer.cpp
    src/viewers/CsvViewer.cpp
    src/viewers/ArchiveViewer.cpp
    src/viewers/GitViewer.cpp
    src/viewers/OfficeViewer.cpp
    src/viewers/MarkdownViewer.h
    src/viewers/MarkdownViewer.cpp
    src/viewers/HtmlViewer.h
    src/viewers/HtmlViewer.cpp
    src/viewers/WebViewHost.h
    src/viewers/WebViewHost.cpp
    src/viewers/VideoViewer.cpp
)

qt_add_executable(SpringQuickLook.Qt WIN32
    ${SOURCES}
    resources/resources.qrc
    resources/app.rc
)

target_include_directories(SpringQuickLook.Qt PRIVATE
    src
    third_party/pdfium/include
    third_party/webview2/include
)

target_link_libraries(SpringQuickLook.Qt PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Xml Qt6::Svg Qt6::SvgWidgets
    user32 shell32 ole32 gdi32 strmiids shlwapi windowscodecs psapi
)

target_compile_definitions(SpringQuickLook.Qt PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(SpringQuickLook.Qt PRIVATE /utf-8 /W3 /EHsc)
endif()

# Native dependencies are loaded at runtime from the executable directory.
add_custom_command(TARGET SpringQuickLook.Qt POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/pdfium/pdfium.dll"
        "$<TARGET_FILE_DIR:SpringQuickLook.Qt>/pdfium.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SpringQuickLook.Native64.dll"
        "$<TARGET_FILE_DIR:SpringQuickLook.Qt>/SpringQuickLook.Native64.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/WebView2Loader.dll"
        "$<TARGET_FILE_DIR:SpringQuickLook.Qt>/WebView2Loader.dll"
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/LAVFilters-x64"
        "$<TARGET_FILE_DIR:SpringQuickLook.Qt>/LAVFilters-x64"
    COMMENT "Copying native runtime dependencies"
)