# Optional features, chosen per variant in variant.cmake:
#   set(FW_FEATURES SD_LOG)
# Each known feature becomes FW_FEATURE_<NAME>=1 or =0 for the app, so code can say #if FW_FEATURE_SD_LOG.
# A variant that does not set FW_FEATURES gets FW_DEFAULT_FEATURES (what the Powerlytics B1 has always had).
#
#   SD_LOG     SD-card telemetry archive and terminal log (platform/services/src/app_sd_card.c)
#   IO_POINTS  the board's analog inputs, digital inputs and relays as points. Off in a Modbus-only variant: hello
#              announces only MI_1, no AI/DI/RO point is sampled or reported, and relay commands are refused.
set(FW_KNOWN_FEATURES SD_LOG IO_POINTS)
set(FW_DEFAULT_FEATURES SD_LOG IO_POINTS)

if(NOT DEFINED FW_FEATURES)
  set(FW_FEATURES ${FW_DEFAULT_FEATURES})
endif()
foreach(_f IN LISTS FW_FEATURES)
  if(NOT _f IN_LIST FW_KNOWN_FEATURES)
    message(FATAL_ERROR "Unknown firmware feature ${_f} in FW_FEATURES (known: ${FW_KNOWN_FEATURES})")
  endif()
endforeach()
set(FW_FEATURE_DEFINES "")
foreach(_f IN LISTS FW_KNOWN_FEATURES)
  if(_f IN_LIST FW_FEATURES)
    list(APPEND FW_FEATURE_DEFINES FW_FEATURE_${_f}=1)
  else()
    list(APPEND FW_FEATURE_DEFINES FW_FEATURE_${_f}=0)
  endif()
endforeach()
