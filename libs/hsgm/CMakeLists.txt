kk_add_library(hsgm
  SOURCES src/input.cpp src/text.cpp src/graph.cpp src/diag.cpp src/views.cpp src/propagation.cpp src/consistency.cpp src/width.cpp src/structure.cpp src/cluster.cpp src/summary.cpp
  PUBLIC_DEPS kk_core kk_index)

kk_add_tests(hsgm SOURCES tests/support.cpp tests/diag_test.cpp tests/views_test.cpp tests/propagation_test.cpp tests/consistency_test.cpp tests/width_test.cpp tests/structure_test.cpp tests/cluster_test.cpp tests/summary_test.cpp)
