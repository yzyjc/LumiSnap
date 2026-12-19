#pragma once
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Capture.Frames.h>
#pragma comment(lib,"runtimeobject.lib")
#pragma comment(lib,"oleaut32.lib")

namespace irSupport {
// Query driver metadata only. An IR source may belong to a different group
// from the currently selected color camera.
enum class Request { Infrared, AnyCamera };
template<class Callback> void detect(Request request,Callback callback) noexcept {
    using namespace winrt::Windows::Media::Capture::Frames;
    using winrt::Windows::Foundation::AsyncStatus;
    try {
        MediaFrameSourceGroup::FindAllAsync().Completed(
            [request,callback](auto const& op, AsyncStatus status) noexcept {
                try {
                    if (status == AsyncStatus::Completed) {
                        for (auto const& group : op.GetResults())
                            for (auto const& source : group.SourceInfos()) {
                                const auto kind=source.SourceKind();
                                if (kind==MediaFrameSourceKind::Infrared ||
                                    (request==Request::AnyCamera && kind==MediaFrameSourceKind::Color))
                                    return callback(true);
                            }
                        return callback(false);
                    }
                } catch (...) {}
                // A failed query is not proof that no camera exists.
                callback(request==Request::AnyCamera);
            });
    } catch (...) { callback(request==Request::AnyCamera); }
}
}
