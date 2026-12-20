find_package(doctest CONFIG REQUIRED)

add_executable(typeset_tests
    main.cpp
    test_geom.cpp
    test_encoding.cpp
    test_font_files.cpp
    test_notation.cpp
    test_raster.cpp
    test_inline.cpp
    test_page.cpp
    test_flow3.cpp
    test_obj.cpp
    test_keep.cpp
    test_continuous.cpp
    test_view.cpp
    test_document_text.cpp
    test_reflow.cpp
    test_vertical_continuous.cpp
)
target_link_libraries(typeset_tests PRIVATE typeset doctest::doctest)
target_include_directories(typeset_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
if(TARGET typeset_mermaid)
    target_sources(typeset_tests PRIVATE test_mermaid.cpp)
    target_link_libraries(typeset_tests PRIVATE typeset_mermaid)
endif()
if(TARGET typeset_md)
    target_sources(typeset_tests PRIVATE test_md.cpp)
    target_link_libraries(typeset_tests PRIVATE typeset_md)
endif()

add_test(NAME typeset_tests COMMAND typeset_tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
