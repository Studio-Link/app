project(slaudio C)

set(SRCS slaudio.c record.c hwgain.c)

# system (hardware) input volume backends, see hwgain.h
if(APPLE)
  list(APPEND SRCS hwgain_mac.c)
elseif(WIN32)
  list(APPEND SRCS hwgain_win.c)
else()
  find_path(SL_PULSE_INCLUDE_DIR pulse/pulseaudio.h)
  if(SL_PULSE_LIBRARY AND SL_PULSE_INCLUDE_DIR)
    list(APPEND SRCS hwgain_pulse.c)
    set(SL_HWGAIN_PULSE ON)
  else()
    message(STATUS "slaudio: libpulse headers not found, "
      "system input volume disabled")
  endif()
endif()

if(STATIC)
  add_library(${PROJECT_NAME} OBJECT ${SRCS})
else()
  add_library(${PROJECT_NAME} MODULE ${SRCS})
endif()

target_link_libraries(${PROJECT_NAME} PUBLIC
  sl_common SL::portaudio SL::samplerate SL::FLAC m)

if(SL_HWGAIN_PULSE)
  target_compile_definitions(${PROJECT_NAME} PRIVATE SL_HAVE_PULSE)
  target_include_directories(${PROJECT_NAME} PRIVATE ${SL_PULSE_INCLUDE_DIR})
  target_link_libraries(${PROJECT_NAME} PUBLIC ${SL_PULSE_LIBRARY})
endif()
