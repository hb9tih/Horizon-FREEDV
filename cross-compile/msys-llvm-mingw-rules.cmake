# Pass include paths on the command line so MSYS can translate them for the
# native Windows compiler. MSYS cannot translate paths inside response files.
set(CMAKE_C_USE_RESPONSE_FILE_FOR_INCLUDES 0)
set(CMAKE_CXX_USE_RESPONSE_FILE_FOR_INCLUDES 0)
