# Apple (macOS / iOS) application bundle helpers.
set( OTDU_APPLE_BUNDLE_ID "org.opentdu.OpenTDU" CACHE STRING "Apple bundle identifier" )
set( OTDU_APPLE_BUNDLE_VERSION "0.2.0" CACHE STRING "CFBundleShortVersionString" )
set( OTDU_APPLE_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity used for the bundle ('-' = ad-hoc)" )

if ( CMAKE_SYSTEM_NAME STREQUAL "iOS" )
    set( OTDU_APPLE_BUNDLE_IS_FLAT TRUE )
else()
    set( OTDU_APPLE_BUNDLE_IS_FLAT FALSE )
endif()

function( otdu_apple_bundle_dirs TARGET PREFIX )
    if ( OTDU_APPLE_BUNDLE_IS_FLAT )
        set( ${PREFIX}_FRAMEWORKS_DIR "$<TARGET_BUNDLE_DIR:${TARGET}>/Frameworks" PARENT_SCOPE )
        set( ${PREFIX}_RESOURCES_DIR "$<TARGET_BUNDLE_DIR:${TARGET}>" PARENT_SCOPE )
        set( ${PREFIX}_RESOURCES_TO_FRAMEWORKS "Frameworks" PARENT_SCOPE )
    else()
        set( ${PREFIX}_FRAMEWORKS_DIR "$<TARGET_BUNDLE_CONTENT_DIR:${TARGET}>/Frameworks" PARENT_SCOPE )
        set( ${PREFIX}_RESOURCES_DIR "$<TARGET_BUNDLE_CONTENT_DIR:${TARGET}>/Resources" PARENT_SCOPE )
        set( ${PREFIX}_RESOURCES_TO_FRAMEWORKS "../Frameworks" PARENT_SCOPE )
    endif()
endfunction()

# Turns TARGET into an application bundle named <OUTPUT_NAME>.app
function( otdu_apple_bundle TARGET )
    cmake_parse_arguments( ARG "" "DISPLAY_NAME" "" ${ARGN} )

    get_target_property( OTDU_BUNDLE_EXECUTABLE ${TARGET} OUTPUT_NAME )
    if ( NOT OTDU_BUNDLE_EXECUTABLE )
        set( OTDU_BUNDLE_EXECUTABLE ${TARGET} )
    endif()
    if ( NOT ARG_DISPLAY_NAME )
        set( ARG_DISPLAY_NAME ${OTDU_BUNDLE_EXECUTABLE} )
    endif()

    set( OTDU_BUNDLE_DISPLAY_NAME "${ARG_DISPLAY_NAME}" )
    set( OTDU_BUNDLE_ID "${OTDU_APPLE_BUNDLE_ID}" )
    set( OTDU_BUNDLE_VERSION "${OTDU_APPLE_BUNDLE_VERSION}" )

    if ( OTDU_APPLE_BUNDLE_IS_FLAT )
        set( OTDU_BUNDLE_PLATFORM_KEYS "" )
    else()
        if ( CMAKE_OSX_DEPLOYMENT_TARGET )
            set( OTDU_BUNDLE_MIN_OS "${CMAKE_OSX_DEPLOYMENT_TARGET}" )
        else()
            set( OTDU_BUNDLE_MIN_OS "11.0" )
        endif()
        set( OTDU_BUNDLE_PLATFORM_KEYS
"    <key>LSMinimumSystemVersion</key>
    <string>${OTDU_BUNDLE_MIN_OS}</string>
    <key>LSApplicationCategoryType</key>
    <string>public.app-category.racing-games</string>
    <key>NSHighResolutionCapable</key>
    <true/>
    <key>NSSupportsAutomaticGraphicsSwitching</key>
    <true/>" )
    endif()

    set( OTDU_BUNDLE_PLIST "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_Info.plist" )
    configure_file( "${OTDU_BASE_FOLDER}/resources/apple/Info.plist.in" "${OTDU_BUNDLE_PLIST}" @ONLY )

    set_target_properties( ${TARGET} PROPERTIES
                           MACOSX_BUNDLE TRUE
                           MACOSX_BUNDLE_INFO_PLIST "${OTDU_BUNDLE_PLIST}"
                           MACOSX_BUNDLE_GUI_IDENTIFIER "${OTDU_BUNDLE_ID}"
                           XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${OTDU_BUNDLE_ID}"
                           XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "${OTDU_APPLE_CODESIGN_IDENTITY}" )

    if ( OTDU_APPLE_BUNDLE_IS_FLAT )
        set_target_properties( ${TARGET} PROPERTIES INSTALL_RPATH "@executable_path/Frameworks" )
    else()
        set_target_properties( ${TARGET} PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks" )
    endif()
    set_target_properties( ${TARGET} PROPERTIES BUILD_WITH_INSTALL_RPATH TRUE )
endfunction()

# Signs the bundle (nested dylibs first, then the bundle itself). Must be called
# after every other POST_BUILD command touching the bundle has been registered.
function( otdu_apple_bundle_sign TARGET )
    find_program( OTDU_CODESIGN codesign REQUIRED )
    otdu_apple_bundle_dirs( ${TARGET} OTDU_SIGN )

    set( OTDU_SIGN_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_codesign.cmake" )
    file( WRITE "${OTDU_SIGN_SCRIPT}"
"function( otdu_sign OTDU_ITEM )
    execute_process( COMMAND \"${OTDU_CODESIGN}\" --force --sign \"${OTDU_APPLE_CODESIGN_IDENTITY}\" --timestamp=none \"\${OTDU_ITEM}\"
                     RESULT_VARIABLE OTDU_RESULT )
    if ( NOT OTDU_RESULT EQUAL 0 )
        message( FATAL_ERROR \"codesign failed for '\${OTDU_ITEM}'\" )
    endif()
endfunction()

file( GLOB OTDU_NESTED \"\${FRAMEWORKS_DIR}/*.dylib\" \"\${FRAMEWORKS_DIR}/*.framework\" )
foreach( OTDU_ITEM \${OTDU_NESTED} )
    otdu_sign( \"\${OTDU_ITEM}\" )
endforeach()
otdu_sign( \"\${BUNDLE_DIR}\" )
" )

    add_custom_command(
        TARGET ${TARGET}
        POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                "-DFRAMEWORKS_DIR=${OTDU_SIGN_FRAMEWORKS_DIR}"
                "-DBUNDLE_DIR=$<TARGET_BUNDLE_DIR:${TARGET}>"
                -P "${OTDU_SIGN_SCRIPT}"
        COMMENT "Signing ${TARGET} bundle (identity '${OTDU_APPLE_CODESIGN_IDENTITY}')..."
        VERBATIM )
endfunction()
