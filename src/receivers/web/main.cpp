#include "receivers/queryhelpers.h"
#include "cli.h"

int main(int argc, char **argv)
{
    if (const auto status = dispatchHardwareQuery(argc, argv))
        return *status;
    return WebReport::runWebCli(argc, argv);
}
