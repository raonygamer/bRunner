# safetyhook looks Zydis up as an installed package; it uses the copy bJIT builds instead.
if(NOT TARGET Zydis)
    message(FATAL_ERROR "bJIT's Zydis target must exist before safetyhook is added")
endif()
set(Zydis_FOUND TRUE)
