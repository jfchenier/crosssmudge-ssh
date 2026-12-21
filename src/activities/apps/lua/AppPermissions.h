#pragma once

#include <string>
#include <vector>

// Which device permissions the user has allowed for each Lua app. An app
// asks in manifest.json ("permissions": ["network", ...]); the first launch,
// and any launch after an update that asks for more, shows a prompt. Answers
// are kept in /.crosssmudge/app-permissions.json; deleting an app's entry
// there (or the file) makes it ask again.
namespace app_permissions {

// Permissions that need the user's consent. Other names in a manifest are
// ignored.
bool isKnown(const std::string& permission);

// What the permission lets an app do, for the prompt.
const char* describe(const std::string& permission);

// Requested permissions that are known and not allowed yet.
std::vector<std::string> missing(const std::string& appId, const std::vector<std::string>& requested);

// Remember that the user allowed these for the app.
bool allow(const std::string& appId, const std::vector<std::string>& permissions);

}  // namespace app_permissions
