add_executable(memscope_tests test_main.cpp test_core.cpp test_analysis.cpp test_ui.cpp test_report.cpp)
memscope_configure(memscope_tests)
target_link_libraries(memscope_tests PRIVATE memscope_core)
add_test(NAME unit COMMAND memscope_tests)

find_package(Python3 COMPONENTS Interpreter)
foreach(example leaky clean service heavy heap_errors)
  add_executable(example_${example} ${PROJECT_SOURCE_DIR}/examples/${example}.cpp)
  memscope_configure(example_${example})
  target_link_libraries(example_${example} PRIVATE Threads::Threads)
  if(WIN32 OR APPLE)
    target_link_libraries(example_${example} PRIVATE memscope::agent)
  endif()
  # Keep line info and stop allocations from being optimized away.
  target_compile_options(example_${example} PRIVATE $<IF:$<BOOL:${MSVC}>,/Zi,-g$<SEMICOLON>-O0$<SEMICOLON>-w>)
endforeach()

if(Python3_FOUND)
  add_test(NAME end_to_end
           COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/end_to_end.py
                   $<TARGET_FILE:memscope> $<TARGET_FILE_DIR:memscope> ${PROJECT_SOURCE_DIR})
  set_tests_properties(end_to_end PROPERTIES TIMEOUT 180)
endif()
