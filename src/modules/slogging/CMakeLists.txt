project(slogging C)

# slstats is shared with webapp. It uses baresip and is used by its modules, so
# it is built into the module that is part of all variants.
set(SRCS slogging.c ../../core/slstats.c ../../core/slstats.h)

if(STATIC)
  add_library(${PROJECT_NAME} OBJECT ${SRCS})
else()
  add_library(${PROJECT_NAME} MODULE ${SRCS})
endif()


# embedded CA certificates (slcacert)
target_link_libraries(${PROJECT_NAME} PUBLIC sl_common)
