# The points profile: configured points (digital, counter, analog, relay, Modbus), rules, events and telemetry.
# Cloud counterpart: device-core buildWireConfig. Used by Powerlytics; SkyMetric and VidhyutMetrics next.
set(_pts "${FW_ROOT}/profiles/points/src")
set(FW_PROFILE_SOURCES
  "${_pts}/config_apply.c"
  "${_pts}/mb_plan.c"
  "${_pts}/modbus_config_flash.c"
  "${_pts}/modbus_config_json.c"
  "${_pts}/points_engine.c"
  "${_pts}/points_profile.c"
)
set(FW_PROFILE_INCLUDES "${FW_ROOT}/profiles/points/include")
