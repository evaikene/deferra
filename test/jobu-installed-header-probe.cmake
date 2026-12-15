# Keep the probe in this build so CMake retains the selected toolchain, compiler
# flags and fmt usage requirements. Linking a JobU target would also introduce
# checkout includes and defeat the installed-header closure check.
find_package(fmt CONFIG REQUIRED)
set(JOBU_HEADER_PROBE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/jobu-header-probe")
set(JOBU_HEADER_PROBE_PREFIX "${JOBU_HEADER_PROBE_DIRECTORY}/prefix")
set(JOBU_HEADER_PROBE_SOURCES)

# Subclasses can include these support headers without any preceding includes.
set(probe_headers ${JOBU_INSTALL_PUBLIC_HEADERS} core/application_priv.hpp)
if(TARGET tui)
    list(APPEND probe_headers tui/tui_object_priv.hpp tui/widget_priv.hpp tui/layout_priv.hpp tui/box_layout_priv.hpp)
endif()
foreach(header IN LISTS probe_headers)
    string(REPLACE "/" "_" source_name "${header}")
    set(source "${JOBU_HEADER_PROBE_DIRECTORY}/${source_name}.cpp")
    file(WRITE "${source}" "#include <jb/${header}>\n")
    list(APPEND JOBU_HEADER_PROBE_SOURCES "${source}")
endforeach()

# Exercise the installed extension hook separately from ordinary public headers.
if(TARGET tui)
    set(layout_source "${JOBU_HEADER_PROBE_DIRECTORY}/layout_subclass.cpp")
    file(WRITE "${layout_source}" [=[
#include <jb/tui/layout.hpp>
#include <jb/tui/layout_priv.hpp>

struct CustomLayoutPrivate : jb::tui::priv::LayoutPrivate {};

class CustomLayout final : public jb::tui::Layout {
public:
    CustomLayout()
        : Layout(*new CustomLayoutPrivate)
    {}

    void arrange(jb::tui::Rect) override {}
    auto compute_size_hints() const -> jb::tui::LayoutSizeHints override { return {}; }
};
]=])
    list(APPEND JOBU_HEADER_PROBE_SOURCES "${layout_source}")

    set(box_source "${JOBU_HEADER_PROBE_DIRECTORY}/box_layout_subclass.cpp")
    file(WRITE "${box_source}" [=[
#include <jb/tui/box_layout.hpp>
#include <jb/tui/box_layout_priv.hpp>

struct CustomBoxPrivate : jb::tui::priv::BoxLayoutPrivate {
    CustomBoxPrivate()
        : BoxLayoutPrivate(jb::tui::Orientation::Vertical)
    {}
};

class CustomBox final : public jb::tui::BoxLayout {
public:
    CustomBox()
        : BoxLayout(*new CustomBoxPrivate)
    {}
};
]=])
    list(APPEND JOBU_HEADER_PROBE_SOURCES "${box_source}")

    set(widget_source "${JOBU_HEADER_PROBE_DIRECTORY}/widget_subclass.cpp")
    file(WRITE "${widget_source}" [=[
#include <jb/tui/widget.hpp>
#include <jb/tui/widget_priv.hpp>

struct CustomWidgetPrivate : jb::tui::priv::WidgetPrivate {};

class CustomWidget final : public jb::tui::Widget {
public:
    CustomWidget()
        : Widget(*new CustomWidgetPrivate)
    {}
};
]=])
    list(APPEND JOBU_HEADER_PROBE_SOURCES "${widget_source}")
endif()

# This support header is intentionally non-standalone. Instantiate its owning
# Object/Signal API to check the inline implementation in a valid context.
set(signal_source "${JOBU_HEADER_PROBE_DIRECTORY}/object_signal.cpp")
file(WRITE "${signal_source}"
    "#include <jb/core/object.hpp>\nvoid check() { jb::core::Object receiver; jb::core::Signal<int> signal; signal.connect(&receiver, [](int) {}); }\n")
list(APPEND JOBU_HEADER_PROBE_SOURCES "${signal_source}")

add_library(jobu-installed-header-probe OBJECT EXCLUDE_FROM_ALL ${JOBU_HEADER_PROBE_SOURCES})
target_compile_features(jobu-installed-header-probe PRIVATE cxx_std_20)
target_link_libraries(jobu-installed-header-probe PRIVATE fmt::fmt)
target_include_directories(jobu-installed-header-probe PRIVATE
    "${JOBU_HEADER_PROBE_PREFIX}/${CMAKE_INSTALL_INCLUDEDIR}")
foreach(module IN LISTS JOBU_INSTALL_MODULES)
    target_include_directories(jobu-installed-header-probe PRIVATE
        "${JOBU_HEADER_PROBE_PREFIX}/${CMAKE_INSTALL_INCLUDEDIR}/jb/${module}")
endforeach()
