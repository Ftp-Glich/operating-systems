add_executable(lab3_unit unit.cpp)
target_link_libraries(lab3_unit PRIVATE lab3_core)

foreach(stack mutex lock-free)
  add_test(NAME lab3.unit.${stack} COMMAND lab3_unit ${stack})
  set_tests_properties(lab3.unit.${stack} PROPERTIES TIMEOUT 30 LABELS unit)
endforeach()

# Link wrappers inject failures into the benchmark without adding test hooks to lab3.
add_executable(lab3_benchmark_edges benchmark_edges.cpp ../src/benchmark.cpp)
target_include_directories(lab3_benchmark_edges PRIVATE ../src)
target_link_libraries(lab3_benchmark_edges PRIVATE lab3_core)
target_link_options(lab3_benchmark_edges PRIVATE
  "LINKER:--wrap,pthread_create"
  "LINKER:--wrap,pthread_join"
  "LINKER:--wrap,pthread_cond_wait"
  "LINKER:--wrap,sched_yield"
  "LINKER:--wrap,_ZN4lab310MutexStack4pushEi"
  "LINKER:--wrap,_ZN4lab310MutexStack3popEv")

foreach(scenario starvation last-push lost-item duplicate-item invalid-item
                 writer-error create-first create-partial)
  add_test(NAME lab3.component.${scenario} COMMAND lab3_benchmark_edges ${scenario})
  set_tests_properties(lab3.component.${scenario} PROPERTIES TIMEOUT 15 LABELS component)
endforeach()

foreach(scenario matrix edges stress arguments)
  add_test(NAME lab3.component.${scenario}
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/component.py"
      "$<TARGET_FILE:lab3>" "${scenario}")
  set_tests_properties(lab3.component.${scenario} PROPERTIES TIMEOUT 60 LABELS component)
endforeach()
