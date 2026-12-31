cmake_minimum_required(VERSION 3.21)
project(SpringQuickLookQt VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Network Xml Svg SvgWidgets)

if(NOT WIN32)
    # Linux/Unix dependencies:
    #  - Qt Multimedia: video/audio preview (FFmpeg backend)
    #  - X11/Xtst: global key recording through the XRecord extension
    #  - Qt WebEngine: full HTML rendering when available (QTextBrowser else)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Multimedia MultimediaWidgets)
    find_package(X11 REQUIRED)
    if(NOT X11_Xtst_FOUND)
        message(FATAL_ERROR "libXtst (XRecord) is required: install libxtst-dev")
    endif()
    find_package(Qt6 6.4 QUIET COMPONENTS WebEngineWidgets)
endif()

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
    src/ui/FindBar.h
    src/ui/FindBar.cpp
    src/ui/BusyIndicator.cpp
    src/viewers/ViewerRegistry.cpp
    src/viewers/CodeHighlighter.h
    src/viewers/CodeHighlighter.cpp
    src/viewers/InfoPanelViewer.cpp
    src/viewers/SearchableWidget.h
    src/viewers/FolderViewer.cpp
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

set(PLATFORM_SOURCES)
if(WIN32)
    set(PLATFORM_SOURCES resources/app.rc)
endif()

qt_add_executable(SpringQuickLook.Qt WIN32
    ${SOURCES}
    resources/resources.qrc
    ${PLATFORM_SOURCES}
)

target_include_directories(SpringQuickLook.Qt PRIVATE
    src
    third_party/pdfium/include
)

if(WIN32)
    target_include_directories(SpringQuickLook.Qt PRIVATE
        third_party/webview2/include
    )
    target_link_libraries(SpringQuickLook.Qt PRIVATE
        user32 shell32 ole32 gdi32 strmiids shlwapi windowscodecs psapi
    )
    target_compile_definitions(SpringQuickLook.Qt PRIVATE
        UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    )
    if(MSVC)
        target_compile_options(SpringQuickLook.Qt PRIVATE /utf-8 /W3 /EHsc)
    endif()
else()
    target_link_libraries(SpringQuickLook.Qt PRIVATE
        ${CMAKE_DL_LIBS}
        Qt6::Multimedia Qt6::MultimediaWidgets
        X11::X11 X11::Xtst
    )
    if(Qt6WebEngineWidgets_FOUND)
        target_link_libraries(SpringQuickLook.Qt PRIVATE Qt6::WebEngineWidgets)
        target_compile_definitions(SpringQuickLook.Qt PRIVATE SQR_HAS_WEBENGINE)
    endif()
endif()

target_link_libraries(SpringQuickLook.Qt PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Xml Qt6::Svg Qt6::SvgWidgets
)

# Native dependencies are loaded at runtime from the executable directory.
if(WIN32)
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
endif()