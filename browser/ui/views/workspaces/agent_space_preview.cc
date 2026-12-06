/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "brave/browser/ui/views/workspaces/agent_space_preview.h"

#include <algorithm>
#include <utility>

#include "base/functional/bind.h"
#include "base/task/bind_post_task.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace workspaces {
namespace {

content::WebContents* ContentsOf(tabs::TabHandle handle) {
  tabs::TabInterface* tab = handle.Get();
  return tab ? tab->GetContents() : nullptr;
}

// Used when the page has no size yet (a tab that was never shown).
constexpr gfx::Size kFallbackPageSize(1280, 800);
constexpr base::TimeDelta kCaptureTimeout = base::Seconds(2);

}  // namespace

AgentSpacePreview::AgentSpacePreview(tabs::TabHandle tab,
                                     int output_width,
                                     ImageCallback callback)
    : content::WebContentsObserver(ContentsOf(tab)),
      tab_(tab),
      output_width_(std::max(1, output_width)),
      callback_(std::move(callback)) {
  if (!web_contents()) {
    return;
  }
  capturer_scope_ = web_contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
      /*is_activity=*/false);
  timer_.Start(
      FROM_HERE, kRefreshInterval,
      base::BindRepeating(&AgentSpacePreview::Capture, base::Unretained(this)));
  Capture();
}

AgentSpacePreview::~AgentSpacePreview() = default;

void AgentSpacePreview::WebContentsDestroyed() {
  // The page is gone: there is nothing to release the capturer count on.
  capturer_scope_.ReplaceClosure(base::DoNothing());
  timer_.Stop();
}

void AgentSpacePreview::Capture() {
  if (capture_pending_ || !web_contents() ||
      !web_contents()->GetPrimaryMainFrame()) {
    return;
  }
  content::RenderWidgetHostView* view =
      web_contents()->GetPrimaryMainFrame()->GetView();
  if (!view || !view->IsSurfaceAvailableForCopy()) {
    return;
  }
  gfx::Size page_size = view->GetViewBounds().size();
  if (page_size.IsEmpty()) {
    page_size = kFallbackPageSize;
  }
  const int output_height =
      std::max(1, static_cast<int>(static_cast<int64_t>(output_width_) *
                                   page_size.height() / page_size.width()));
  capture_pending_ = true;
  view->CopyFromSurface(
      gfx::Rect(), gfx::Size(output_width_, output_height), kCaptureTimeout,
      base::BindPostTaskToCurrentDefault(base::BindOnce(
          &AgentSpacePreview::OnCaptured, weak_factory_.GetWeakPtr())));
}

void AgentSpacePreview::OnCaptured(
    const content::CopyFromSurfaceResult& result) {
  capture_pending_ = false;
  if (!result.has_value() || result->bitmap.drawsNothing()) {
    return;
  }
  callback_.Run(gfx::ImageSkia::CreateFrom1xBitmap(result->bitmap));
}

}  // namespace workspaces
