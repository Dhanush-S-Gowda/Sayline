# A test whose tool is missing: a failure in CI, an explicit skip elsewhere.
if("$ENV{SAYLINE_REQUIRE_ALL}" STREQUAL "1")
    message(FATAL_ERROR "${TOOL} is required")
endif()
message("SKIP: ${TOOL} is not installed")
