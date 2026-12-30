# factory_core_create_web_image(<app_web_dir>)
#
# Builds the SPIFFS image of the "storage" partition from the shared files of common/factory_core/web and the files of
# the app, and adds it to `idf.py flash`. Call it from the CMakeLists.txt of the app's main component, after
# idf_component_register(). A file name used on both sides is an error, because one would silently hide the other.
set(FACTORY_CORE_WEB_DIR "${CMAKE_CURRENT_LIST_DIR}/web")

function(factory_core_create_web_image app_web_dir)
    get_filename_component(app_web_path "${app_web_dir}" ABSOLUTE)
    set(staged_web_dir "${CMAKE_BINARY_DIR}/web_image")
    file(REMOVE_RECURSE "${staged_web_dir}")
    file(GLOB web_files CONFIGURE_DEPENDS "${FACTORY_CORE_WEB_DIR}/*" "${app_web_path}/*")
    foreach(web_file IN LISTS web_files)
        get_filename_component(web_file_name "${web_file}" NAME)
        if(EXISTS "${staged_web_dir}/${web_file_name}")
            message(FATAL_ERROR "${web_file_name} exists in both ${FACTORY_CORE_WEB_DIR} and ${app_web_path}")
        endif()
        configure_file("${web_file}" "${staged_web_dir}/${web_file_name}" COPYONLY)
    endforeach()
    spiffs_create_partition_image(storage "${staged_web_dir}" FLASH_IN_PROJECT)
endfunction()
