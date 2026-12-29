#pragma once
namespace fifa {
// Makes the game's two recompiled DLLs loadable by name. Before the game's launcher runs.
void RegisterGuestModules();
}  // namespace fifa
