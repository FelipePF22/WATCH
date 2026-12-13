FILE(GLOB_RECURSE app_sources ${CMAKE_SOURCE_DIR}/src/*.*)
idf_component_register(SRCS ${app_sources})
# o ESP-IDF trata avisos como erro; o código do relógio foi feito para o Arduino (mais tolerante)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error -Wno-format-truncation -Wno-unused-variable -Wno-unused-function)
