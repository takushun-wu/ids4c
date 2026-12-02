file(MAKE_DIRECTORY "${TEST_DIR}/db")
file(WRITE "${TEST_DIR}/input.dat" "土\t⿱十一\n士\t{士}⿱十一\n")

execute_process(COMMAND "${CLI}" --database normalize-test --import "${TEST_DIR}/input.dat"
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0)
    message(FATAL_ERROR "Import failed: ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --normalize "⿱十一" --find-root
    --normalize-equivalence ignore_unique --max-results 10 --output-format json --json-unicode escaped
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output MATCHES "\\\\u571F" OR NOT output MATCHES "\\\\u58EB" OR NOT output MATCHES "\"complete\":true")
    message(FATAL_ERROR "Multi-result normalization failed: ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --normalize "㇯日月"
    --unresolved-operation drop --output-format json
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT output MATCHES "\"candidates\":\\[\\]")
    message(FATAL_ERROR "Unresolved operation did not return an empty list: ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --normalize "⿱十一" --max-results 0
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 2 OR NOT error MATCHES "max-results")
    message(FATAL_ERROR "Invalid limit was not rejected: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --normalize "⿱十一" --normalize-equivalence invalid
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 2 OR NOT error MATCHES "normalize-equivalence")
    message(FATAL_ERROR "Invalid equivalence was not rejected: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --query "土" --normalize "士"
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 2 OR NOT error MATCHES "exactly one operation")
    message(FATAL_ERROR "Conflicting operations were not rejected: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --query "<search=土,士>" --profile
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT error MATCHES "\\[profile\\] index_term")
    message(FATAL_ERROR "Component index diagnostics were not reported: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --query "<search=土,士>" --profile --early-search-stroke-prune
    WORKING_DIRECTORY "${TEST_DIR}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT error MATCHES "early_stroke_pruned=")
    message(FATAL_ERROR "Experimental early-stroke diagnostics were not reported: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --query "<search=土>" --progress
    --output-format json WORKING_DIRECTORY "${TEST_DIR}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT error MATCHES "\\[query\\] Complete" OR output MATCHES "\\[query\\]")
    message(FATAL_ERROR "Query progress was missing or polluted stdout: ${status} ${output} ${error}")
endif()

execute_process(COMMAND "${CLI}" --database normalize-test --query "⿴土⬚" --profile-verbose
    --output-format json WORKING_DIRECTORY "${TEST_DIR}"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 0 OR NOT error MATCHES "\\[profile-verbose\\] fallback_reason" OR
   NOT error MATCHES "\\[profile-verbose\\] prepared_program" OR output MATCHES "\\[profile-verbose\\]")
    message(FATAL_ERROR "Verbose diagnostics were missing or polluted stdout: ${status} ${output} ${error}")
endif()
