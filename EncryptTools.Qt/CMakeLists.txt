cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/../VERSION" ENCRYPTTOOLS_VERSION LIMIT_COUNT 1)
string(STRIP "${ENCRYPTTOOLS_VERSION}" ENCRYPTTOOLS_VERSION)
project(encryptTools VERSION ${ENCRYPTTOOLS_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets Gui Core Concurrent Network Svg)
find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
find_path(LIBARCHIVE_INCLUDE_DIR NAMES archive.h)
find_library(LIBARCHIVE_LIBRARY NAMES archive)
if(NOT LIBARCHIVE_INCLUDE_DIR OR NOT LIBARCHIVE_LIBRARY)
  message(FATAL_ERROR "libarchive development files are required")
endif()

add_executable(encryptTools WIN32 MACOSX_BUNDLE
  src/main.cpp
  src/core/AppPaths.cpp
  src/core/CryptoUtils.cpp
  src/core/CryptoService.cpp
  src/core/PasswordFile.cpp
  src/core/PasswordImport.cpp
  src/core/PasswordService.cpp
  src/core/ImageEffects.cpp
  src/core/Logger.cpp
  src/core/TaskProgress.cpp
  src/ui/MainWindow.cpp
  src/ui/FileWorkspace.cpp
  src/ui/FileWorkspaceTask.cpp
  src/ui/FileWorkspaceRecovery.cpp
  src/ui/FileWorkspaceTable.cpp
  src/ui/FileWorkspaceDetails.cpp
  src/ui/FileWorkspaceUtils.cpp
  src/ui/ImageWorkspace.cpp
  src/ui/LogWorkspace.cpp
  src/ui/PasswordManager.cpp
  src/ui/CreatePasswordDialog.cpp
  resources/resources.qrc
)

target_include_directories(encryptTools PRIVATE src ${LIBARCHIVE_INCLUDE_DIR})
target_link_libraries(encryptTools PRIVATE
  Qt6::Widgets
  Qt6::Gui
  Qt6::Core
  Qt6::Concurrent
  Qt6::Network
  Qt6::Svg
  OpenSSL::Crypto
  ${LIBARCHIVE_LIBRARY}
)

function(encrypttools_enable_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endfunction()
encrypttools_enable_warnings(encryptTools)

if(UNIX AND NOT APPLE)
  set_target_properties(encryptTools PROPERTIES
    BUILD_RPATH "$ORIGIN/lib"
    INSTALL_RPATH "$ORIGIN")
elseif(WIN32)
  target_sources(encryptTools PRIVATE resources/app.rc)
elseif(APPLE)
  set_target_properties(encryptTools PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER com.xiaowen1448.encrypttools
    MACOSX_BUNDLE_BUNDLE_NAME encryptTools
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_ICON_FILE encryptTools.icns
  )
  set_source_files_properties(resources/encryptTools.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(encryptTools PRIVATE resources/encryptTools.icns)
endif()

include(CTest)
option(BUILD_TESTING "Build tests" ON)
if(BUILD_TESTING)
  add_executable(workspace_combo_box_style_test tests/workspace_combo_box_style_test.cpp)
  target_include_directories(workspace_combo_box_style_test PRIVATE src)
  target_link_libraries(workspace_combo_box_style_test PRIVATE Qt6::Widgets)
  encrypttools_enable_warnings(workspace_combo_box_style_test)
  add_test(NAME workspace_combo_box_style_test COMMAND workspace_combo_box_style_test)
  set_tests_properties(workspace_combo_box_style_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(app_paths_test tests/app_paths_test.cpp src/core/AppPaths.cpp src/core/PasswordFile.cpp src/core/CryptoUtils.cpp)
  target_include_directories(app_paths_test PRIVATE src)
  target_link_libraries(app_paths_test PRIVATE Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(app_paths_test)
  add_test(NAME app_paths_test COMMAND app_paths_test)
  add_executable(logger_test tests/logger_test.cpp src/core/AppPaths.cpp src/core/Logger.cpp)
  target_include_directories(logger_test PRIVATE src)
  target_link_libraries(logger_test PRIVATE Qt6::Core)
  encrypttools_enable_warnings(logger_test)
  add_test(NAME logger_test COMMAND logger_test)
  add_executable(file_workspace_decrypt_test
    tests/file_workspace_decrypt_test.cpp
    src/ui/FileWorkspace.cpp
    src/ui/FileWorkspaceTask.cpp
    src/ui/FileWorkspaceRecovery.cpp
    src/ui/FileWorkspaceTable.cpp
    src/ui/FileWorkspaceDetails.cpp
    src/ui/FileWorkspaceUtils.cpp
    src/core/AppPaths.cpp
    src/core/CryptoService.cpp
    src/core/CryptoUtils.cpp
    src/core/PasswordFile.cpp
    src/core/PasswordService.cpp
    src/core/Logger.cpp
    src/core/TaskProgress.cpp
    resources/resources.qrc
  )
  target_include_directories(file_workspace_decrypt_test PRIVATE src)
  target_link_libraries(file_workspace_decrypt_test PRIVATE
    Qt6::Widgets Qt6::Gui Qt6::Core Qt6::Concurrent Qt6::Network Qt6::Svg OpenSSL::Crypto)
  encrypttools_enable_warnings(file_workspace_decrypt_test)
  add_test(NAME file_workspace_decrypt_test COMMAND file_workspace_decrypt_test)
  set_tests_properties(file_workspace_decrypt_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  add_executable(core_test tests/core_test.cpp src/core/CryptoService.cpp src/core/CryptoUtils.cpp src/core/PasswordFile.cpp)
  target_include_directories(core_test PRIVATE src ${LIBARCHIVE_INCLUDE_DIR})
  target_link_libraries(core_test PRIVATE Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(core_test)
  add_test(NAME core_test COMMAND core_test)
  add_executable(password_import_test tests/password_import_test.cpp src/core/AppPaths.cpp src/core/PasswordImport.cpp src/core/PasswordFile.cpp src/core/PasswordService.cpp src/core/CryptoUtils.cpp)
  target_include_directories(password_import_test PRIVATE src ${LIBARCHIVE_INCLUDE_DIR})
  target_link_libraries(password_import_test PRIVATE Qt6::Core OpenSSL::Crypto ${LIBARCHIVE_LIBRARY})
  encrypttools_enable_warnings(password_import_test)
  add_test(NAME password_import_test COMMAND password_import_test)
  add_executable(image_test tests/image_test.cpp src/core/ImageEffects.cpp src/core/CryptoUtils.cpp)
  target_include_directories(image_test PRIVATE src)
  target_link_libraries(image_test PRIVATE Qt6::Gui Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(image_test)
  add_test(NAME image_test COMMAND image_test)
  add_executable(task_progress_test tests/task_progress_test.cpp src/core/TaskProgress.cpp)
  target_include_directories(task_progress_test PRIVATE src)
  target_link_libraries(task_progress_test PRIVATE Qt6::Core)
  encrypttools_enable_warnings(task_progress_test)
  add_test(NAME task_progress_test COMMAND task_progress_test)
  add_executable(crypto_auth_test tests/crypto_auth_test.cpp src/core/CryptoService.cpp src/core/CryptoUtils.cpp src/core/PasswordFile.cpp src/core/PasswordService.cpp src/core/AppPaths.cpp)
  target_include_directories(crypto_auth_test PRIVATE src)
  target_link_libraries(crypto_auth_test PRIVATE Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(crypto_auth_test)
  add_test(NAME crypto_auth_test COMMAND crypto_auth_test)
  add_executable(crypto_resume_test tests/crypto_resume_test.cpp src/core/CryptoService.cpp src/core/CryptoUtils.cpp src/core/PasswordFile.cpp)
  target_include_directories(crypto_resume_test PRIVATE src)
  target_link_libraries(crypto_resume_test PRIVATE Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(crypto_resume_test)
  add_test(NAME crypto_resume_test COMMAND crypto_resume_test)
  add_executable(crypto_header_update_test tests/crypto_header_update_test.cpp src/core/CryptoService.cpp src/core/CryptoUtils.cpp src/core/PasswordFile.cpp)
  target_include_directories(crypto_header_update_test PRIVATE src)
  target_link_libraries(crypto_header_update_test PRIVATE Qt6::Core OpenSSL::Crypto)
  encrypttools_enable_warnings(crypto_header_update_test)
  add_test(NAME crypto_header_update_test COMMAND crypto_header_update_test)
endif()

install(TARGETS encryptTools
  RUNTIME DESTINATION bin
  BUNDLE DESTINATION .
)
