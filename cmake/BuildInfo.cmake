# Report the checkout that produced this binary without requiring Git to build
# an exported source tree. Leave the header untouched for incremental builds.
execute_process(COMMAND git rev-parse --short=12 HEAD
  WORKING_DIRECTORY "${SOURCE_ROOT}"
  OUTPUT_VARIABLE revision OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT revision MATCHES "^[0-9a-f]+$")
  set(revision "local")
endif()
file(CONFIGURE OUTPUT "${OUTPUT_HEADER}"
  CONTENT "#define VESPER_COMMIT \"@revision@\"\n" @ONLY)
