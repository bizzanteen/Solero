if(NOT EXISTS "${SOLERO_EXECUTABLE}")
  message(FATAL_ERROR "Cannot publish missing Solero executable: ${SOLERO_EXECUTABLE}")
endif()

# Different build directories can finish concurrently. Use a distinct temporary
# link for each and atomically replace the shared target when linking succeeds.
string(SHA256 build_id "${SOLERO_EXECUTABLE}")
set(pending_link "${SOLERO_LAUNCH_LINK}.${build_id}.tmp")
file(REMOVE "${pending_link}")
file(CREATE_LINK "${SOLERO_EXECUTABLE}" "${pending_link}" SYMBOLIC)
file(RENAME "${pending_link}" "${SOLERO_LAUNCH_LINK}")
