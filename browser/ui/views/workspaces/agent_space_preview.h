/* Copyright (c) 2026 The Brave Authors. All rights reserved.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this file,
 * You can obtain one at https://mozilla.org/MPL/2.0/. */

#ifndef BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_PREVIEW_H_
#define BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_PREVIEW_H_

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/gfx/image/image_skia.h"

namespace workspaces {

// A live preview of a tab: its page is captured now and then every few
// seconds, so previews of videos and live pages keep moving. The tab does not
// have to be on screen; while a preview exists the page keeps rendering
// (still reported as hidden to the page). Owned by whatever shows the preview
// and destroyed with it, which stops the capture.
class AgentSpacePreview : public content::WebContentsObserver {
 public:
  using ImageCallback = base::RepeatingCallback<void(const gfx::ImageSkia&)>;

  static constexpr base::TimeDelta kRefreshInterval = base::Seconds(3);

  // `output_width` is in pixels; the height follows the page's aspect ratio.
  AgentSpacePreview(tabs::TabHandle tab,
                    int output_width,
                    ImageCallback callback);
  AgentSpacePreview(const AgentSpacePreview&) = delete;
  AgentSpacePreview& operator=(const AgentSpacePreview&) = delete;
  ~AgentSpacePreview() override;

  // The tab this preview captures.
  tabs::TabHandle tab() const { return tab_; }

 private:
  void Capture();
  void OnCaptured(const content::CopyFromSurfaceResult& result);

  // content::WebContentsObserver:
  void WebContentsDestroyed() override;

  tabs::TabHandle tab_;
  int output_width_;
  ImageCallback callback_;
  bool capture_pending_ = false;
  // Keeps the page rendering while it is not visible.
  base::ScopedClosureRunner capturer_scope_;
  base::RepeatingTimer timer_;
  base::WeakPtrFactory<AgentSpacePreview> weak_factory_{this};
};

}  // namespace workspaces

#endif  // BRAVE_BROWSER_UI_VIEWS_WORKSPACES_AGENT_SPACE_PREVIEW_H_
