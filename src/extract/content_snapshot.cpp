#include "castlemist/extract/content_snapshot.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_text_names.h"

#include <algorithm>
#include <utility>

namespace castlemist::extract {
namespace {

// Raise this when the content map starts to read other files or names for the same game:
// two snapshots of different readers are not compared, so nothing looks changed by it.
constexpr int kReader = 1;

} // namespace

db::ContentSnapshot content_snapshot() {
    db::ContentSnapshot out;
    out.revision = cmap::revision();
    out.reader = kReader;
    const auto names = cmap::text_names();
    for (const cmap::ContentRef& o : cmap::objects()) {
        if (o.type != cmap::CONTENT_TYPE_ITEM && o.type != cmap::CONTENT_TYPE_SKIN &&
            o.type != cmap::CONTENT_TYPE_OUTFIT && o.type != cmap::CONTENT_TYPE_MOUNT_SKIN)
            continue;
        db::ContentRow row;
        row.type = o.type;
        row.id = o.id;
        const auto& files = cmap::resolve_all(o.type, o.id);
        std::copy_n(files.begin(), std::min(files.size(), row.files.size()), row.files.begin());
        row.name = names->name(o.type, o.id);
        out.rows.push_back(std::move(row));
    }
    return out;
}

} // namespace castlemist::extract
