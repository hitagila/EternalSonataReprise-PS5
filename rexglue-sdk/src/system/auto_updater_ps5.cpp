/**
 * ReXGlue runtime - PS5 AutoUpdater::ApplyAndRestart.
 *
 * A PS5 title is replaced as a whole folder (FTP / package), and /app0 is not
 * the title's to rewrite while it runs, so there is never an update to apply.
 */

#include <rex/system/auto_updater.h>

namespace rex::system {

bool AutoUpdater::ApplyAndRestart(const std::filesystem::path& /*install_root*/,
                                  const std::filesystem::path& /*executable_path*/) {
  return false;
}

}  // namespace rex::system
