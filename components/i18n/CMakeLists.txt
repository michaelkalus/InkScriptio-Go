set(i18n_c "${CMAKE_CURRENT_BINARY_DIR}/i18n_table.c")

idf_component_register(
    SRCS "i18n.c" "${i18n_c}"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
)

# The table follows every translation and every source file with texts. A wrong
# translation stops the build.
idf_build_get_property(i18n_root PROJECT_DIR)
idf_build_get_property(i18n_python PYTHON)
file(GLOB_RECURSE i18n_deps CONFIGURE_DEPENDS
    "${i18n_root}/po/*.po" "${i18n_root}/main/*.[ch]" "${i18n_root}/components/*.[ch]")
# A removed file, or a new one with an old date, changes only this list.
set(i18n_list "${CMAKE_CURRENT_BINARY_DIR}/i18n_files.txt")
file(GENERATE OUTPUT "${i18n_list}" CONTENT "${i18n_deps}\n")
add_custom_command(
    OUTPUT "${i18n_c}"
    COMMAND "${i18n_python}" "${i18n_root}/tools/i18n.py" generate --out "${i18n_c}"
    DEPENDS "${i18n_root}/tools/i18n.py" "${i18n_root}/components/ui/fonts/gen_fonts.sh" "${i18n_list}" ${i18n_deps}
    COMMENT "Translations"
    VERBATIM
)
