idf_component_register(
    SRCS "store_name.c" "store_inf.c" "rec_lease.c" "svc_store.c"
    INCLUDE_DIRS "include"
    REQUIRES fatfs svc_fsutil hal_storage
)
