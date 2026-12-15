set(fixture "${CMAKE_CURRENT_BINARY_DIR}/itch-cli-test.itch")
execute_process(
    COMMAND "${GEN}" "${fixture}" --seed 42 --events 6
    RESULT_VARIABLE gen_result
)
if(NOT "${gen_result}" STREQUAL "0")
    file(REMOVE "${fixture}")
    message(FATAL_ERROR "mlab-gen failed: ${gen_result}")
endif()

execute_process(
    COMMAND "${REPLAY}" "${fixture}" --stats --symbols TEST --dump-top 1
    RESULT_VARIABLE replay_result
    OUTPUT_VARIABLE replay_output
)
execute_process(
    COMMAND "${REPLAY}" "${fixture}" --type-counts
    RESULT_VARIABLE counts_result
    OUTPUT_VARIABLE counts_output
)
execute_process(
    COMMAND "${REPLAY}" "${fixture}" --dump-top 1 at 34200000000001 --stats --resting --symbols TEST
    RESULT_VARIABLE snapshot_result
    OUTPUT_VARIABLE snapshot_output
)
execute_process(
    COMMAND "${REPLAY}" "${fixture}" --resting
    RESULT_VARIABLE resting_result
    OUTPUT_VARIABLE resting_output
)
file(REMOVE "${fixture}")
if(NOT "${resting_result}" STREQUAL "0" OR
   NOT "${resting_output}" STREQUAL "resting books=1 nonempty=0 orders=0 shares=0\n")
    message(FATAL_ERROR "Unexpected end-of-day resting summary (${resting_result}):\n${resting_output}")
endif()
set(expected_counts [=[A 1
D 1
E 1
H 1
R 1
S 6
U 1
X 2
total 14
]=])
if(NOT "${counts_result}" STREQUAL "0" OR NOT "${counts_output}" STREQUAL "${expected_counts}")
    message(FATAL_ERROR "Unexpected type counts (${counts_result}):\n${counts_output}")
endif()

set(expected [=[messages=14 unsupported=0 symbols=1 trade_prints=1 broken_trades=0 errors=0 unknown_orders=0 crossed_updates=0 session_event=C
TEST locate=1
BIDS
ASKS
]=])
if(NOT "${replay_result}" STREQUAL "0" OR NOT "${replay_output}" STREQUAL "${expected}")
    message(FATAL_ERROR "Unexpected replay result (${replay_result}):\n${replay_output}")
endif()

string(FIND "${snapshot_output}"
    "messages=6 unsupported=0 symbols=1 trade_prints=0 broken_trades=0 errors=0 unknown_orders=0 crossed_updates=0 session_event=Q"
    snapshot_stats_index
)
string(REGEX MATCH "[0-9]+ 10 1" snapshot_level "${snapshot_output}")
string(FIND "${snapshot_output}" "resting books=1 nonempty=1 orders=1 shares=10\nTEST locate=1 trading_state=T "
    snapshot_resting_index
)
if(NOT "${snapshot_result}" STREQUAL "0" OR snapshot_stats_index EQUAL -1 OR
   snapshot_level STREQUAL "" OR snapshot_resting_index EQUAL -1)
    message(FATAL_ERROR "Unexpected timestamped snapshot (${snapshot_result}):\n${snapshot_output}")
endif()
