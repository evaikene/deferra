add_library(tui STATIC application.cpp box_layout.cpp focus_priv.cpp geometry.cpp input_dispatch_priv.cpp label.cpp layout.cpp layout_geometry_priv.cpp layout_tree_priv.cpp painter.cpp render_tree_priv.cpp renderer_priv.cpp screen_buffer.cpp text.cpp text_scanner_priv.cpp unicode_priv.cpp widget.cpp)
target_compile_features(tui PUBLIC cxx_std_20)
target_link_libraries(tui PUBLIC core)

jobu_install_library(tui tui COMPONENT Tui HEADERS
    application.hpp box_layout.hpp cell.hpp events.hpp geometry.hpp input.hpp label.hpp layout.hpp painter.hpp screen_buffer.hpp size_policy.hpp text.hpp widget.hpp
    SUPPORT_HEADERS box_layout_priv.hpp layout_priv.hpp tui_object_priv.hpp widget_priv.hpp)
