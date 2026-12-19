// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

namespace platform
{

// Large pieces of memory, such as the blocks of a run and the buffers of a recording, go back to the system as soon as
// they are freed. To be called at the start of main().
void SetUpAllocator();

} // namespace platform
