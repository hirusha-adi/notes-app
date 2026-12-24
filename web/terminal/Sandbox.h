#pragma once

// Call only in the PTY child after changing to the selected directory.
// The caller owns workspaceFd and must close all descriptors above 2 before
// execve. On failure exit immediately, as restrictions can be partially active.
bool sandbox(int workspaceFd);
