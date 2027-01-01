/// @file
/// @brief The size a body gives its effects (castlemist/extract/body_scale.h).

#include "castlemist/extract/body_scale.h"

#include <exception>

#include "castlemist/extract/rig_props.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"

#include "internal.h"

namespace castlemist::extract {

float body_scale(Gw2Dat& dat, uint32_t file_id) {
    RigProps props = read_rig_props(dat, file_id);
    try {
        const auto tpl = castlemist::tpl::get_or_auto_load();
        if (!props.found && file_id && tpl)
            props = read_rig_props(dat, castlemist::model::Extractor(load_modl_bytes_by_fileid(dat, file_id), *tpl).extract().skeleton.externalRef);
    } catch (const std::exception&) {   // then it is as a person's
    }
    return props.master_scale;
}

} // namespace castlemist::extract
