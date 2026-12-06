file( GLOB OTDU_EXI_SRC "${OTDU_BASE_FOLDER}/tools/xbox_importer/main.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_import.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/dlc_install.cpp"
                        "${OTDU_BASE_FOLDER}/tools/mod_packer/mod_pack_writer.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/stfs_package.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_bank.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_database.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_texture.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_render_file.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_camera.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_xmb.cpp"
                        "${OTDU_BASE_FOLDER}/tools/xbox_importer/xbox_vmf.cpp"
                        "${OTDU_SRC_FOLDER}/core/arg_parser.cpp"
                        "${OTDU_SRC_FOLDER}/core/ed_xmb.cpp"
                        "${OTDU_SRC_FOLDER}/core/logger.cpp"
                        "${OTDU_SRC_FOLDER}/core/mutex.cpp"
                        "${OTDU_SRC_FOLDER}/filesystem/file_map.cpp"
                        "${OTDU_SRC_FOLDER}/filesystem/bank_writer.cpp"
                        "${OTDU_SRC_FOLDER}/flash/vmf/vmf_document.cpp")

add_executable( opentdu_xboxImporter ${OTDU_EXI_SRC} )
set_property(TARGET opentdu_xboxImporter PROPERTY FOLDER "Tools")

if ( WIN32 )
    target_link_libraries( opentdu_xboxImporter winmm Pathcch Shlwapi
                           debug "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Debug/zsd.lib"
                           optimized "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Release/zs.lib" )
else()
    target_link_libraries( opentdu_xboxImporter "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/libz.a" )
endif ( WIN32 )

if ( TARGET SDL3::SDL3-static )
    target_link_libraries( opentdu_xboxImporter SDL3::SDL3-static )
    target_compile_definitions( opentdu_xboxImporter PRIVATE OTDU_XBOX_IMPORTER_PICKER )
endif()

if ( WIN32 )
    set_target_properties( opentdu_xboxImporter PROPERTIES OUTPUT_NAME "opentdu_xboximporter_${CMAKE_GENERATOR_PLATFORM}")
elseif ( APPLE )
    set_target_properties( opentdu_xboxImporter PROPERTIES OUTPUT_NAME "opentdu_xboximporter_darwin")
else()
    set_target_properties( opentdu_xboxImporter PROPERTIES OUTPUT_NAME "opentdu_xboximporter_unix")
endif()

add_definitions( -DOTDU_LOG_STDOUT )
add_definitions( -DOTDU_FILE_NO_CONTEXT_SUPPORT )
