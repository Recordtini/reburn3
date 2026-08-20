#pragma once

#include <Windows.h>

void Inject();

// Called by the launcher after LoadLibraryW has returned, so patch and IPC
// initialization never run while the target process holds the loader lock.
extern "C" __declspec(dllexport) DWORD WINAPI ReburnInitialize(LPVOID);
