#pragma once

namespace cellui {

// Facts about the machine the program runs on.

// How many cores (logical ones: a hyperthread counts) this process may run on, at
// least 1. On Linux the affinity mask is counted, so a container or `taskset`
// limit is honoured; elsewhere it is what the hardware reports.
int availableCoreCount();

}  // namespace cellui
