#pragma once

#include <string>

// Per-user file associations under HKCU\Software\Classes (no admin required).
// Registering sets a ProgID for the common video extensions; unregistering only
// removes entries that still point at us.
bool registerFileAssociations(const std::wstring& exePath);
bool unregisterFileAssociations();
bool areFileAssociationsRegistered();
