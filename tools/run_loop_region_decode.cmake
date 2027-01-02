# Generate the two deterministic local fixtures and run the real decoder check.
# CTest registers this only when the FFmpeg executable is available; decode
# or fixture failures are fatal, never labelled as a successful skip.
file(MAKE_DIRECTORY "${WORK_DIR}")
foreach(EXT nut mkv)
  set(PATH "${WORK_DIR}/region.${EXT}")
  execute_process(COMMAND "${FFMPEG}" -hide_banner -loglevel error -y
    -f lavfi -i testsrc2=size=64x48:rate=25:duration=4
    -f lavfi -i "aevalsrc=0.3*sin(2*PI*777*t)+0.2*sin(2*PI*333*t):s=48000:d=4"
    -c:v ffv1 -pix_fmt yuv444p -c:a pcm_s16le -ac 2 -output_ts_offset 7 "${PATH}"
    RESULT_VARIABLE STATUS)
  if(NOT "${STATUS}" STREQUAL "0")
    message(FATAL_ERROR "FFmpeg ${EXT} fixture generation failed: ${STATUS}")
  endif()
endforeach()
execute_process(COMMAND "${CHECKER}" "${WORK_DIR}/region.nut" "${WORK_DIR}/region.mkv"
  RESULT_VARIABLE STATUS)
if(NOT "${STATUS}" STREQUAL "0")
  message(FATAL_ERROR "Loop region decoder regression failed: ${STATUS}")
endif()
