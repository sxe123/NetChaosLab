if(NOT DEFINED NETCHAOS_ENDPOINTS_EXAMPLE OR
   NOT EXISTS "${NETCHAOS_ENDPOINTS_EXAMPLE}")
    message(FATAL_ERROR "NETCHAOS_ENDPOINTS_EXAMPLE must name an existing executable")
endif()
if(NOT DEFINED NETCHAOS_TEST_DIR)
    message(FATAL_ERROR "NETCHAOS_TEST_DIR is required")
endif()

file(REMOVE_RECURSE "${NETCHAOS_TEST_DIR}")
file(MAKE_DIRECTORY "${NETCHAOS_TEST_DIR}")

execute_process(
    COMMAND "${NETCHAOS_ENDPOINTS_EXAMPLE}"
    WORKING_DIRECTORY "${NETCHAOS_TEST_DIR}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE stdout
    ERROR_VARIABLE stderr
)
if(NOT "${result}" STREQUAL "0")
    message(FATAL_ERROR
        "Endpoint example failed with exit code ${result}\n"
        "stdout:\n${stdout}\n"
        "stderr:\n${stderr}")
endif()

set(report_path "${NETCHAOS_TEST_DIR}/endpoint-report.json")
if(NOT EXISTS "${report_path}")
    message(FATAL_ERROR "Endpoint example did not write endpoint-report.json")
endif()
file(READ "${report_path}" report_json)

string(JSON schema_version ERROR_VARIABLE json_error GET "${report_json}" schema_version)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${schema_version}" STREQUAL "1")
    message(FATAL_ERROR "Endpoint report schema version is invalid: ${json_error}")
endif()

string(JSON seed ERROR_VARIABLE json_error GET "${report_json}" simulation seed)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${seed}" STREQUAL "2026")
    message(FATAL_ERROR "Endpoint report has an unexpected seed: ${json_error}")
endif()

string(JSON requested ERROR_VARIABLE json_error GET "${report_json}" simulation requested_packets)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${requested}" STREQUAL "2")
    message(FATAL_ERROR "Endpoint report has an unexpected packet count: ${json_error}")
endif()

string(JSON route_count ERROR_VARIABLE json_error LENGTH "${report_json}" routes)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${route_count}" STREQUAL "2")
    message(FATAL_ERROR "Endpoint report should contain exactly two directed routes: ${json_error}")
endif()

string(JSON first_source ERROR_VARIABLE json_error GET "${report_json}" routes 0 source)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${first_source}" STREQUAL "1")
    message(FATAL_ERROR "Endpoint routes are not sorted by source/destination: ${json_error}")
endif()

string(JSON first_destination ERROR_VARIABLE json_error GET "${report_json}" routes 0 destination)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${first_destination}" STREQUAL "100")
    message(FATAL_ERROR "First endpoint route should be 1 -> 100: ${json_error}")
endif()

string(JSON second_source ERROR_VARIABLE json_error GET "${report_json}" routes 1 source)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${second_source}" STREQUAL "100")
    message(FATAL_ERROR "Second endpoint route should be 100 -> 1: ${json_error}")
endif()


if(NOT stdout MATCHES "1 -> 100: 1 packets, 1 bytes pending")
    message(FATAL_ERROR "Endpoint example did not show a live per-route queue snapshot")
endif()

string(JSON first_route_capacity ERROR_VARIABLE json_error
    GET "${report_json}" routes 0 fault_profile max_pending_bytes)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${first_route_capacity}" STREQUAL "4096")
    message(FATAL_ERROR "Endpoint route report is missing its byte queue capacity")
endif()

string(JSON first_route_peak_bytes ERROR_VARIABLE json_error
    GET "${report_json}" routes 0 packets peak_pending_bytes)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${first_route_peak_bytes}" STREQUAL "1")
    message(FATAL_ERROR "Endpoint route report has an unexpected peak pending byte count")
endif()
