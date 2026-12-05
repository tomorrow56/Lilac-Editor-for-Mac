cmake_minimum_required(VERSION 3.20)
project(LilacEditor VERSION 0.3.1 LANGUAGES CXX)

add_library(sakura_core core/document.cpp core/edit_macro.cpp)
target_include_directories(sakura_core PUBLIC core)
target_compile_features(sakura_core PUBLIC cxx_std_20)
set_target_properties(sakura_core PROPERTIES CXX_EXTENSIONS OFF)

include(CTest)
if(BUILD_TESTING)
  add_executable(document_test tests/document_test.cpp)
  target_link_libraries(document_test PRIVATE sakura_core)
  add_test(NAME document_test COMMAND document_test)
endif()

option(SAKURA_BUILD_GUI "Build the Qt Widgets app" OFF)
if(SAKURA_BUILD_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
  find_package(Iconv REQUIRED)
  add_executable(sakura_cross MACOSX_BUNDLE app/main.cpp)
  target_compile_definitions(sakura_cross PRIVATE LILAC_EDITOR_VERSION="${PROJECT_VERSION}")
  set_source_files_properties(app/Lilac.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(sakura_cross PRIVATE app/Lilac.icns)
  qt_add_resources(sakura_cross "syntax" PREFIX "/" FILES app/syntax_rules.json)
  target_link_libraries(sakura_cross PRIVATE sakura_core Qt6::Widgets Qt6::Network Iconv::Iconv)
  if(APPLE)
    enable_language(OBJCXX)
    set_target_properties(sakura_cross PROPERTIES MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/app/Info.plist.in")
    target_sources(sakura_cross PRIVATE app/mac_app_icon.mm app/mac_function_keys.mm app/mac_writing_tools.mm)
    set_source_files_properties(app/mac_writing_tools.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(sakura_cross PRIVATE "-framework AppKit" "-framework Carbon")
    set_target_properties(sakura_cross PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
  endif()
  set_target_properties(sakura_cross PROPERTIES
    OUTPUT_NAME "Lilac Editor"
    MACOSX_BUNDLE_BUNDLE_NAME "Lilac Editor"
    MACOSX_BUNDLE_ICON_FILE "Lilac.icns"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.sakura-editor-cross.app")
endif()
