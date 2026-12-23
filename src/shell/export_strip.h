/// @file
/// @brief Fills a window's ExportStrip (ui/widgets.slint) with the exports that run now.

#pragma once

#include <slint.h>

#include <chrono>
#include <memory>
#include <optional>

#include "castlemist/ui/export_jobs.h"

namespace castlemist::shell {

/// @p Row is the ExportJobRow of the window's own Slint module.
template <class Row>
class ExportStripFeed {
public:
    /// @p ui must outlive this. @p owner: that tool's exports only.
    template <class Ui>
    void start(Ui& ui, std::optional<castlemist::ui::ExportOwner> owner = std::nullopt) {
        ui->set_export_jobs(rows_);
        ui->on_export_cancel([](int id) { castlemist::ui::cancel_export_job(id); });
        timer_.start(slint::TimerMode::Repeated, std::chrono::milliseconds(200), [this, owner] { refresh(owner); });
    }

private:
    void refresh(std::optional<castlemist::ui::ExportOwner> owner) {
        auto now = castlemist::ui::export_job_views(owner);
        while (shown_.size() > now.size()) {
            shown_.pop_back();
            rows_->erase(shown_.size());
        }
        for (size_t i = 0; i < now.size(); ++i) {
            if (i < shown_.size() && shown_[i] == now[i]) continue;
            const auto& v = now[i];
            Row r;
            r.id = v.id;
            r.title = slint::SharedString(v.title);
            r.step = slint::SharedString(v.step);
            r.time = slint::SharedString(v.time);
            r.progress = v.progress;
            r.can_cancel = v.can_cancel;
            r.stopping = v.stopping;
            if (i < shown_.size()) rows_->set_row_data(i, r);
            else rows_->push_back(r);
        }
        shown_ = std::move(now);
    }

    std::shared_ptr<slint::VectorModel<Row>> rows_ = std::make_shared<slint::VectorModel<Row>>();
    std::vector<castlemist::ui::ExportJobView> shown_;
    slint::Timer timer_;
};

} // namespace castlemist::shell
