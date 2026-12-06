#include <lux/support/debug.hpp>

#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <tuple>

namespace {

// On Windows a failed LUX_ASSERT would otherwise open a modal dialog and hang the test run until someone closes it
class debug_dialogs_listener : public Catch::EventListenerBase
{
public:
    using Catch::EventListenerBase::EventListenerBase;

    void testRunStarting(const Catch::TestRunInfo& test_run_info) override
    {
        std::ignore = test_run_info;
        lux::disable_debug_dialogs();
    }
};

} // namespace

CATCH_REGISTER_LISTENER(debug_dialogs_listener)
