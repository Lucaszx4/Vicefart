#pragma once
#include <functional>
#include <string>

namespace vf::jobs {

// Posts a blocking task (spawn, teleport, clearWanted, giveWeapon, revealMap, modelChange)
// to run on the dedicated worker script fiber so the UI fiber never freezes.
bool post(const std::string& label, std::function<void()> fn);
bool busy();
std::string currentLabel();

// Called by workerMain fiber (registered with scriptRegisterAdditionalThread).
void workerLoop();
void stop();

}  // namespace vf::jobs
