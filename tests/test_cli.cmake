if(NOT DEFINED NETCHAOS_CLI OR NOT EXISTS "${NETCHAOS_CLI}")
    message(FATAL_ERROR "NETCHAOS_CLI must name an existing executable")
endif()
if(NOT DEFINED NETCHAOS_TEST_DIR)
    message(FATAL_ERROR "NETCHAOS_TEST_DIR is required")
endif()

file(REMOVE_RECURSE "${NETCHAOS_TEST_DIR}")
file(MAKE_DIRECTORY "${NETCHAOS_TEST_DIR}")

function(run_cli expected_result)
    execute_process(
        COMMAND "${NETCHAOS_CLI}" ${ARGN}
        WORKING_DIRECTORY "${NETCHAOS_TEST_DIR}"
        RESULT_VARIABLE actual_result
        OUTPUT_VARIABLE stdout
        ERROR_VARIABLE stderr
    )
    if(NOT "${actual_result}" STREQUAL "${expected_result}")
        message(FATAL_ERROR
            "CLI exit code mismatch: expected ${expected_result}, got ${actual_result}\n"
            "stdout:\n${stdout}\n"
            "stderr:\n${stderr}")
    endif()
endfunction()

# Scenario values must load first, then explicit CLI options override them.
set(scenario "${NETCHAOS_TEST_DIR}/scenario.json")
set(report "${NETCHAOS_TEST_DIR}/summary.json")
set(trace "${NETCHAOS_TEST_DIR}/trace.jsonl")
file(WRITE "${scenario}" "{\"packets\": 10, \"seed\": 42, \"payload_bytes\": 16, \"loss_burst_enter\": 0.2, \"loss_burst_exit\": 0.4, \"loss_burst_rate\": 0.8}")
run_cli("0"
    --scenario "${scenario}"
    --packets 5
    --loss-burst-enter 0.3
    --summary-json "${report}"
    --trace "${trace}"
)
if(NOT EXISTS "${report}" OR NOT EXISTS "${trace}")
    message(FATAL_ERROR "CLI did not create requested output files")
endif()

file(READ "${report}" report_json)
string(JSON schema_version ERROR_VARIABLE json_error
    GET "${report_json}" schema_version)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${schema_version}" STREQUAL "1")
    message(FATAL_ERROR "summary JSON has an invalid schema version: ${json_error}")
endif()
string(JSON requested_packets ERROR_VARIABLE json_error
    GET "${report_json}" simulation requested_packets)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${requested_packets}" STREQUAL "5")
    message(FATAL_ERROR "CLI packet override was not applied: ${json_error}")
endif()
string(JSON seed ERROR_VARIABLE json_error GET "${report_json}" simulation seed)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${seed}" STREQUAL "42")
    message(FATAL_ERROR "scenario seed was not retained: ${json_error}")
endif()
string(JSON payload_bytes ERROR_VARIABLE json_error
    GET "${report_json}" simulation payload_bytes)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${payload_bytes}" STREQUAL "16")
    message(FATAL_ERROR "scenario payload size was not retained: ${json_error}")
endif()
string(JSON burst_enter ERROR_VARIABLE json_error
    GET "${report_json}" simulation fault_profile loss_burst_enter_rate)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${burst_enter}" STREQUAL "0.3")
    message(FATAL_ERROR "CLI burst-enter override was not applied: ${json_error}")
endif()
string(JSON burst_exit ERROR_VARIABLE json_error
    GET "${report_json}" simulation fault_profile loss_burst_exit_rate)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${burst_exit}" STREQUAL "0.4")
    message(FATAL_ERROR "scenario burst-exit value was not retained: ${json_error}")
endif()
string(JSON burst_rate ERROR_VARIABLE json_error
    GET "${report_json}" simulation fault_profile loss_burst_rate)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${burst_rate}" STREQUAL "0.8")
    message(FATAL_ERROR "scenario burst loss rate was not retained: ${json_error}")
endif()
file(STRINGS "${trace}" trace_lines)
if(NOT trace_lines)
    message(FATAL_ERROR "trace output is empty")
endif()

# A zero-delivery run must serialize missing latency samples as JSON null.
set(loss_report "${NETCHAOS_TEST_DIR}/all-lost.json")
run_cli("0" --packets 10 --seed 9 --loss 1 --summary-json "${loss_report}")
file(READ "${loss_report}" loss_json)
string(JSON delivered ERROR_VARIABLE json_error GET "${loss_json}" packets delivered)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${delivered}" STREQUAL "0")
    message(FATAL_ERROR "loss-only run should deliver zero packets")
endif()
string(JSON minimum_type ERROR_VARIABLE json_error TYPE "${loss_json}" latency min_ns)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${minimum_type}" STREQUAL "NULL")
    message(FATAL_ERROR "missing latency values must be JSON null")
endif()

# Deterministic burst profile: every packet enters the bad state and remains
# there, so all drops must be attributed to the burst-loss counter.
set(burst_report "${NETCHAOS_TEST_DIR}/burst-loss.json")
run_cli("0"
    --packets 4
    --seed 19
    --loss 0
    --loss-burst-enter 1
    --loss-burst-exit 0
    --loss-burst-rate 1
    --summary-json "${burst_report}"
)
file(READ "${burst_report}" burst_json)
string(JSON burst_total ERROR_VARIABLE json_error GET "${burst_json}" packets dropped)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${burst_total}" STREQUAL "4")
    message(FATAL_ERROR "burst profile should drop all four packets")
endif()
string(JSON burst_count ERROR_VARIABLE json_error GET "${burst_json}" packets burst_dropped)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${burst_count}" STREQUAL "4")
    message(FATAL_ERROR "burst_dropped counter should be four: ${json_error}")
endif()

# Trace and summary paths may not alias one another, even through '..'.
file(MAKE_DIRECTORY "${NETCHAOS_TEST_DIR}/sub")
set(alias_path "${NETCHAOS_TEST_DIR}/alias.json")
set(alias_path_normalized "${NETCHAOS_TEST_DIR}/sub/../alias.json")
run_cli("2"
    --packets 1
    --trace "${alias_path}"
    --summary-json "${alias_path_normalized}"
)
if(EXISTS "${alias_path}")
    message(FATAL_ERROR "CLI created a file for colliding output paths")
endif()

# Output paths may not overwrite the source scenario file.
file(SHA256 "${scenario}" scenario_hash_before)
run_cli("2" --scenario "${scenario}" --trace "${scenario}")
file(SHA256 "${scenario}" scenario_hash_after)
if(NOT "${scenario_hash_before}" STREQUAL "${scenario_hash_after}")
    message(FATAL_ERROR "trace output overwrote its input scenario")
endif()
run_cli("2" --scenario "${scenario}" --summary-json "${scenario}")
file(SHA256 "${scenario}" scenario_hash_after_summary)
if(NOT "${scenario_hash_before}" STREQUAL "${scenario_hash_after_summary}")
    message(FATAL_ERROR "summary output overwrote its input scenario")
endif()

# A finite drop-tail queue bounds pending packets and reports overflow separately.
set(queue_report "${NETCHAOS_TEST_DIR}/queue-limited.json")
run_cli("0"
    --packets 3
    --seed 21
    --max-pending-packets 1
    --summary-json "${queue_report}"
)
file(READ "${queue_report}" queue_json)
string(JSON queue_limit ERROR_VARIABLE json_error
    GET "${queue_json}" simulation fault_profile max_pending_packets)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${queue_limit}" STREQUAL "1")
    message(FATAL_ERROR "CLI queue limit was not included in the report: ${json_error}")
endif()
string(JSON queued_drops ERROR_VARIABLE json_error
    GET "${queue_json}" packets queue_dropped)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${queued_drops}" STREQUAL "2")
    message(FATAL_ERROR "finite queue should drop two packets: ${json_error}")
endif()
string(JSON delivered_queue_packets ERROR_VARIABLE json_error
    GET "${queue_json}" packets delivered)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR
   NOT "${delivered_queue_packets}" STREQUAL "1")
    message(FATAL_ERROR "finite queue should deliver the one admitted packet")
endif()

# A rejected duplicate copy is not counted as original packet loss.
set(duplicate_queue_report "${NETCHAOS_TEST_DIR}/duplicate-queue-limited.json")
run_cli("0"
    --packets 1
    --seed 22
    --duplicate 1
    --max-pending-packets 1
    --summary-json "${duplicate_queue_report}"
)
file(READ "${duplicate_queue_report}" duplicate_queue_json)
string(JSON original_drops ERROR_VARIABLE json_error
    GET "${duplicate_queue_json}" packets dropped)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${original_drops}" STREQUAL "0")
    message(FATAL_ERROR "duplicate-copy overflow must not count as original packet loss")
endif()
string(JSON scheduled_duplicates ERROR_VARIABLE json_error
    GET "${duplicate_queue_json}" packets duplicate_copies_scheduled)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${scheduled_duplicates}" STREQUAL "0")
    message(FATAL_ERROR "a rejected duplicate copy must not count as scheduled")
endif()
string(JSON duplicate_overflow ERROR_VARIABLE json_error
    GET "${duplicate_queue_json}" packets duplicate_queue_dropped)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${duplicate_overflow}" STREQUAL "1")
    message(FATAL_ERROR "duplicate queue overflow counter should be one")
endif()
string(JSON original_delivery_count ERROR_VARIABLE json_error
    GET "${duplicate_queue_json}" packets delivered)
if(NOT "${json_error}" STREQUAL "NOTFOUND" OR NOT "${original_delivery_count}" STREQUAL "1")
    message(FATAL_ERROR "the original packet must remain queued and be delivered")
endif()

# Byte capacity independently bounds the sum of queued payload lengths.
set(byte_queue_report "\${NETCHAOS_TEST_DIR}/byte-queue-limited.json")
run_cli("0"
    --packets 3
    --payload-bytes 2
    --max-pending-bytes 4
    --summary-json "\${byte_queue_report}"
)
file(READ "\${byte_queue_report}" byte_queue_json)
string(JSON byte_capacity ERROR_VARIABLE json_error
    GET "\${byte_queue_json}" simulation fault_profile max_pending_bytes)
if(NOT "\${json_error}" STREQUAL "NOTFOUND" OR NOT "\${byte_capacity}" STREQUAL "4")
    message(FATAL_ERROR "CLI byte queue capacity was not included in summary")
endif()
string(JSON byte_queue_drops ERROR_VARIABLE json_error
    GET "\${byte_queue_json}" packets queue_dropped)
if(NOT "\${json_error}" STREQUAL "NOTFOUND" OR NOT "\${byte_queue_drops}" STREQUAL "1")
    message(FATAL_ERROR "byte capacity should drop one two-byte payload")
endif()
string(JSON peak_queued_bytes ERROR_VARIABLE json_error
    GET "\${byte_queue_json}" packets peak_pending_bytes)
if(NOT "\${json_error}" STREQUAL "NOTFOUND" OR NOT "\${peak_queued_bytes}" STREQUAL "4")
    message(FATAL_ERROR "peak pending bytes should equal four")
endif()
