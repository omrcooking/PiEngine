#pragma once

namespace Pi {

// Phase 2: Optional live in-app GPU frame capture hook via RenderDoc API.
// Safe no-op when RenderDoc is not attached to the process.
class RenderDocHook {
public:
    static bool Initialize();
    static bool IsAttached();
    static bool TriggerCapture();
};

} // namespace Pi
