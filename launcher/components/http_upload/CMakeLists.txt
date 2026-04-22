idf_component_register(
    SRCS "http_upload.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_http_server vfs fatfs
)

# The snprintf calls here deal with user-supplied paths where the compiler
# cannot statically prove the truncation bounds. Truncation is handled at
# runtime via path_is_safe() checks.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wno-error=format-truncation
)
