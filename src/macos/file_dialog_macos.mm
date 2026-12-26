#include "macos/file_dialog_macos.h"

#include "macos/file_dialog_filters.h"
#include "macos/macos_text.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace luil::macos {
    namespace {
        // 확장자들을 형식으로 옮긴다. 순서를 지킨다 — 저장 패널은 확장자 없이 쓴 이름에 첫 형식의 대표
        // 확장자(`preferredFilenameExtension`)를 붙인다. 형식으로 옮기면 거르개에 적은 글이 남지 않아 `jpg`가 `jpeg`가 된다.
        [[nodiscard]] NSArray<UTType*>* content_types(const std::vector<std::u8string>& extensions)
        {
            NSMutableArray<UTType*>* const types { [NSMutableArray array] };
            for (const std::u8string& extension : extensions)
                if (NSString* const text { make_ns_string(extension) }; text != nil)
                    if (UTType* const type { [UTType typeWithFilenameExtension:text] }; type != nil)
                        [types addObject:type];
            return types;
        }

        void configure(NSSavePanel* const panel, const file_dialog_request& request)
        {
            if (NSString* const title { make_ns_string(request.title) }; title != nil && title.length > 0)
            {
                panel.title = title;
                panel.message = title;
            }
            if (NSString* const folder { make_ns_string(request.initial_folder) }; folder != nil && folder.length > 0)
                panel.directoryURL = [NSURL fileURLWithPath:folder isDirectory:YES];
            const panel_filter filter { panel_filter_of(request) };
            NSArray<UTType*>* const types { content_types(filter.extensions) };
            if (types.count > 0)
            {
                panel.allowedContentTypes = types;
                panel.allowsOtherFileTypes = filter.other_extensions_allowed ? YES : NO;
            }
            panel.canCreateDirectories = YES;
        }

        [[nodiscard]] std::u8string path_of(NSURL* const url)
        {
            return url != nil && url.fileURL ? from_ns_string(url.path) : std::u8string {};
        }
    }

    void run_file_dialog(NSWindow* const owner, const file_dialog_request& request, std::function<void(file_dialog_result)> done)
    {
        auto finish { std::make_shared<std::function<void(file_dialog_result)>>(std::move(done)) };
        const std::uint64_t id { request.id };
        NSSavePanel* panel { nil };
        if (request.kind == file_dialog_kind::save)
        {
            NSSavePanel* const save { [NSSavePanel savePanel] };
            if (NSString* const name { make_ns_string(request.default_name) }; name != nil && name.length > 0)
                save.nameFieldStringValue = name;
            panel = save;
        }
        else
        {
            NSOpenPanel* const open { [NSOpenPanel openPanel] };
            const bool folder { request.kind == file_dialog_kind::folder };
            open.canChooseFiles = folder == false;
            open.canChooseDirectories = folder;
            open.allowsMultipleSelection = request.kind == file_dialog_kind::open_multiple;
            open.resolvesAliases = YES;
            panel = open;
        }
        configure(panel, request);

        NSSavePanel* const shown { panel };
        void (^const complete)(NSModalResponse) = ^(NSModalResponse response) {
          file_dialog_result result {};
          result.id = id;
          if (response != NSModalResponseOK)
              result.status = file_dialog_status::cancelled;
          else
          {
              result.status = file_dialog_status::chosen;
              if ([shown isKindOfClass:[NSOpenPanel class]])
              {
                  for (NSURL* const url in ((NSOpenPanel*)shown).URLs)
                      if (std::u8string path { path_of(url) }; path.empty() == false)
                          result.paths.push_back(std::move(path));
              }
              else if (std::u8string path { path_of(shown.URL) }; path.empty() == false)
                  result.paths.push_back(std::move(path));
              if (result.paths.empty())
              {
                  result.status = file_dialog_status::failed;
                  result.error = u8"The panel returned no file path.";
              }
          }
          if (*finish != nullptr)
              (*finish)(std::move(result));
        };
        if (owner != nil && owner.visible)
            [panel beginSheetModalForWindow:owner completionHandler:complete];
        else
            [panel beginWithCompletionHandler:complete];
    }
}
