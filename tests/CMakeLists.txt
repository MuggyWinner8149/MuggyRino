project(chatterino-test)

if(WIN32 AND (MOLTORINO_YOUTUBE_ACCOUNTS OR MOLTORINO_TIKTOK_ACCOUNTS))
    set_source_files_properties(src/SettingsStorage.cpp
        PROPERTIES COMPILE_DEFINITIONS MUGGYRINO_TEST_NATIVE_CREDENTIALS=1)
endif()

if(BUILD_LOG_RECOVERY_TESTS)
    add_executable(chat-log-recovery-test
        src/ChatLogFile.cpp
        src/Test.cpp
        ${CMAKE_SOURCE_DIR}/src/common/QLogging.cpp
        ${CMAKE_SOURCE_DIR}/src/singletons/helper/ChatLogFile.cpp)
    target_include_directories(chat-log-recovery-test PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(chat-log-recovery-test PRIVATE
        Qt${MAJOR_QT_VERSION}::Core GTest::gmock_main)
    add_test(NAME MuggyRino.ChatLogRecovery COMMAND chat-log-recovery-test)
    set_tests_properties(MuggyRino.ChatLogRecovery PROPERTIES TIMEOUT 25)
endif()

if(BUILD_ONBOARDING_TESTS)
    add_executable(muggyrino-onboarding-test
        src/main.cpp
        src/Test.cpp
        src/SplitInput.cpp
        src/SetupPack.cpp
        src/SettingsStorage.cpp
        src/AskMuggy.cpp
        src/StorageReview.cpp
        src/MuggyRinoUpdatesUi.cpp)
    target_include_directories(muggyrino-onboarding-test PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src")
    target_link_libraries(muggyrino-onboarding-test PRIVATE chatterino-lib chatterino-mocks gtest gmock)
    if(CHATTERINO_STATIC_QT_BUILD)
        qt_import_plugins(muggyrino-onboarding-test INCLUDE_BY_TYPE
            platforms Qt::QXcbIntegrationPlugin Qt::QMinimalIntegrationPlugin)
    endif()
    add_test(NAME MuggyRino.Onboarding COMMAND muggyrino-onboarding-test
        --gtest_filter=MuggyRinoJourney.GettingStarted*:MuggyRinoJourney.RecordedChat*:MuggyRinoJourney.Simplified*:SettingsLayout.AdvancedDetails*:SplitReadingSpotTest.ReturnAction*:SetupPack.ForkChatPreview*:MuggyRinoUpdatesUi.MacPreviewReady*:MuggyRinoUpdatesUi.PausedVerification*:MuggyRinoUpdatesUi.SignatureRejection*:MuggyRinoUpdatesUi.AppImageInstallRetry*:StorageReview.*:AskMuggy.*:MuggyRinoJourney.AskMuggy*:SettingsStorage.*:AccountCredentialMigrationTest.*)
    set_tests_properties(MuggyRino.Onboarding PROPERTIES TIMEOUT 40)
endif()

if(NOT BUILD_TESTS)
    return()
endif()

option(CHATTERINO_TEST_USE_PUBLIC_HTTPBIN "Use public httpbin for testing network requests" OFF)

set(test_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/main.cpp
    ${CMAKE_CURRENT_LIST_DIR}/resources/test-resources.qrc
    ${CMAKE_CURRENT_LIST_DIR}/src/Test.hpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Test.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelChatters.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/AccessGuard.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkCommon.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkRequest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NetworkResult.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatterSet.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightPhrase.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Emojis.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/YouTubeInnertubeParser.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ExponentialBackoff.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Helpers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RatelimitBucket.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Hotkeys.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UtilTwitch.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IrcHelpers.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchPubSubClient.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IrcMessageHandler.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HighlightController.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FormatTime.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LimitedQueue.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BasicPubSub.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SeventvEventAPI.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BttvLiveUpdates.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Updates.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MuggyRinoUpdatesUi.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Filters.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LinkParser.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/OpenChannelTarget.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PaletteFavorites.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SavedChatDrafts.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SavedMessages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PowerCommands.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatterLabels.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SetupPack.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SettingsStorage.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/AskMuggy.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/StorageReview.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/InputCompletion.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGDesktopFile.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGHelper.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/XDGDirectory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Selection.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NotebookTab.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/SplitInput.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LinkInfo.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessageLayout.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/QMagicEnum.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ModerationAction.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Scrollbar.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChannelView.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/GifTimer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RoomReviewDialog.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchNameHistory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UsercardAppearance.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TestDrive.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/EditUserNotesDialog.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UsercardMessageHistory.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/UsercardTwitchBadges.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ChatLogFile.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RoomTools.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Commands.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FlagsEnum.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/MessageLayoutContainer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/CancellationToken.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Plugins.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchIrc.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IgnoreController.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/OnceFlag.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/IncognitoBrowser.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/EventSubMessages.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/WebSocketPool.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/NativeMessaging.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ImageUploader.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchChannel.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TwitchUserColor.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FunctionRef.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/InputHighlighter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BalancedResolverResults.cpp

    ${CMAKE_CURRENT_LIST_DIR}/src/lib/Snapshot.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/lib/Snapshot.hpp
    # Add your new file above this line!
    )

add_executable(${PROJECT_NAME} ${test_SOURCES})

if(UNIX)
    target_sources(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/AppImageLauncher.cpp)
endif()

if(APPLE)
    target_sources(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src/GifTimerMac.mm)
    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/src/GifTimerMac.mm
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    set_target_properties(${PROJECT_NAME} PROPERTIES
        OBJCXX_STANDARD ${CMAKE_CXX_STANDARD}
        OBJCXX_STANDARD_REQUIRED ON)
endif()

if(CHATTERINO_SANITIZER_SUPPORT)
    add_sanitizers(${PROJECT_NAME})
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-lib)
target_link_libraries(${PROJECT_NAME} PRIVATE chatterino-mocks)

target_link_libraries(${PROJECT_NAME} PRIVATE gtest gmock)

target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_LIST_DIR}/src")

set_target_properties(${PROJECT_NAME}
    PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
    )

if(CHATTERINO_ENABLE_LTO)
    message(STATUS "Enabling LTO for ${PROJECT_NAME}")
    set_property(TARGET ${PROJECT_NAME}
        PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

if(CHATTERINO_TEST_USE_PUBLIC_HTTPBIN)
    target_compile_definitions(${PROJECT_NAME} PRIVATE CHATTERINO_TEST_USE_PUBLIC_HTTPBIN)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # The warnings are stateful, options from target_compile_options get placed
    # before the cxx flags. /W4 enables the initializer warnings.
    string(REGEX REPLACE "/W4\\b" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    target_compile_options(${PROJECT_NAME} PRIVATE
        /W4
        -Wno-missing-designated-field-initializers
        -Wno-missing-field-initializers
    )
endif()

set_target_properties(${PROJECT_NAME}
    PROPERTIES
    AUTORCC ON
    )

if (CHATTERINO_STATIC_QT_BUILD)
    qt_import_plugins(${PROJECT_NAME} INCLUDE_BY_TYPE
        platforms Qt::QXcbIntegrationPlugin
        Qt::QMinimalIntegrationPlugin
    )
endif ()

target_compile_definitions(${PROJECT_NAME} PRIVATE
    MUGGYRINO_EXPECTED_VERSION="${CMAKE_PROJECT_VERSION}")
gtest_discover_tests(${PROJECT_NAME} WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
