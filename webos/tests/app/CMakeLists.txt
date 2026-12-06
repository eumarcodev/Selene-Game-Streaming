add_subdirectory(e2e)

add_unit_test(test_settings test_settings.c)
add_unit_test(test_network_metrics test_network_metrics.c)

add_subdirectory(backend)
add_subdirectory(ui)