#pragma once
#include <cstdint>

// What starts this program when its user signs in, once it is installed as a package. What a
// package writes in the registry of the user stays private to it: Windows would never see an
// entry of the Run key. It starts instead the task declared in the manifest, while it is on.
namespace tis::signin {
// Refused: turned off by the user in the startup apps of Windows, or by a policy. The program
// cannot turn it on again by itself.
enum class Task : std::uint8_t { Off, On, Refused };
Task task();
Task turn(bool on); // Gives the state it leaves.
bool started();     // Whether Windows started this process at sign-in.
}
