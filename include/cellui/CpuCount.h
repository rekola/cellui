#pragma once

namespace cellui {

// How many CPUs this process may run on (at least 1): the affinity mask where the
// platform has one, so a container or `taskset` limit counts, else the hardware's
// logical processors.
int availableCpuCount();

}  // namespace cellui
