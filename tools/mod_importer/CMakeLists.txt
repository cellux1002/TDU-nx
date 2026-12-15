file( GLOB OTDU_EMI_SRC "${OTDU_BASE_FOLDER}/tools/mod_importer/main.cpp"
                        "${OTDU_BASE_FOLDER}/tools/pc_mod_importer/pc_mod_import.cpp"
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
                        "${OTDU_SRC_FOLDER}/filesystem/host_path.cpp"
                        "${OTDU_SRC_FOLDER}/flash/vmf/vmf_document.cpp")

add_executable( opentdu_modImporter ${OTDU_EMI_SRC} )
set_property(TARGET opentdu_modImporter PROPERTY FOLDER "Tools")
target_include_directories( opentdu_modImporter PRIVATE "${OTDU_BASE_FOLDER}/tools/xbox_importer"
                                                        "${OTDU_BASE_FOLDER}/tools/pc_mod_importer" )

if ( WIN32 )
    target_link_libraries( opentdu_modImporter winmm Pathcch Shlwapi
                           debug "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Debug/zsd.lib"
                           optimized "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/Release/zs.lib" )
else()
    target_link_libraries( opentdu_modImporter "${OTDU_THIRDPARTY_FOLDER}/zlib/lib/libz.a" )
endif ( WIN32 )

if ( TARGET SDL3::SDL3-static )
    target_link_libraries( opentdu_modImporter SDL3::SDL3-static )
    target_compile_definitions( opentdu_modImporter PRIVATE OTDU_MOD_IMPORTER_PICKER )
endif()

if ( WIN32 )
    set_target_properties( opentdu_modImporter PROPERTIES OUTPUT_NAME "opentdu_modimporter_${CMAKE_GENERATOR_PLATFORM}")
elseif ( APPLE )
    set_target_properties( opentdu_modImporter PROPERTIES OUTPUT_NAME "opentdu_modimporter_darwin")
else()
    set_target_properties( opentdu_modImporter PROPERTIES OUTPUT_NAME "opentdu_modimporter_unix")
endif()

add_definitions( -DOTDU_LOG_STDOUT )
add_definitions( -DOTDU_FILE_NO_CONTEXT_SUPPORT )
