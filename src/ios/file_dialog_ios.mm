#include "ios/file_dialog_ios.h"
#include "ios/file_dialog_name.h"

#include "macos/macos_text.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import <objc/runtime.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

// 선택기의 delegate다. 선택기가 delegate를 약하게 쥐므로 선택기에 묶어 함께 산다 (`objc_setAssociatedObject`).
@interface LuilDocumentPickerDelegate : NSObject <UIDocumentPickerDelegate>
@end

namespace luil::ios {
    namespace {
        // delegate를 선택기에 묶는 표식이다. 주소만 쓴다.
        char picker_delegate_key {};

        using finish_function = std::function<void(file_dialog_result)>;

        // 답을 한 번만 낸다. 함수를 꺼내 비우므로 뒤에 온 답은 버려진다.
        void answer(const std::shared_ptr<finish_function>& finish, file_dialog_result result)
        {
            if (finish == nullptr)
                return;
            const finish_function done { std::exchange(*finish, nullptr) };
            if (done != nullptr)
                done(std::move(result));
        }

        void answer_failed(const std::shared_ptr<finish_function>& finish, const std::uint64_t identifier, std::u8string error)
        {
            file_dialog_result result {};
            result.id = identifier;
            result.status = file_dialog_status::failed;
            result.error = std::move(error);
            answer(finish, std::move(result));
        }

        // 띄우기를 청한 선택기가 서는지 0.1초마다 본다. 서면 그만 본다. 그 뒤의 답은 delegate가 낸다.
        //  - UIKit은 선택기를 다른 프로세스에서 불러온 뒤에야 올린다. 청한 뒤 몇 초 동안 띄운 화면이 없는 것으로 보일 수 있다.
        //  - UIKit은 띄우기를 거절해도 알리지 않는다. `attempts`번 보도록 서지 않으면 실패로 답한다.
        //  - block이 선택기를 그때까지 쥔다. 거절된 선택기가 먼저 사라지면 `dealloc`이 그만둠으로 답한다.
        void watch_picker(UIDocumentPickerViewController* const picker, const std::shared_ptr<finish_function>& finish, const std::uint64_t identifier, const int attempts)
        {
            if (*finish == nullptr || picker.presentingViewController != nil)
                return;
            if (attempts <= 0)
            {
                answer_failed(finish, identifier, u8"The document picker could not be presented.");
                return;
            }
            const std::shared_ptr<finish_function> held { finish };
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
              watch_picker(picker, held, identifier, attempts - 1);
            });
        }

        // 선택기를 맨 위의 화면에서 띄운다. 이미 무언가를 띄웠으면(다른 선택기, 공유 시트) 그것에서 띄운다.
        //  - 올라오거나 닫히는 중인 화면 위에는 UIKit이 띄우지 않는다. 0.1초마다 다시 본다.
        //  - 끝내 띄우지 못하면 `failed`로 답한다. 답이 없으면 대화 상자 gate가 잠긴 채 남는다.
        void present_picker(UIViewController* const root, UIDocumentPickerViewController* const picker, const std::shared_ptr<finish_function>& finish
            , const std::uint64_t identifier, const int attempts
        )
        {
            UIViewController* target { root };
            while (target.presentedViewController != nil)
                target = target.presentedViewController;
            bool moving { false };
            for (UIViewController* at { target }; at != nil; at = at.presentingViewController)
                moving = moving || at.isBeingPresented || at.isBeingDismissed;
            // block은 참조를 참조로 담는다. 값으로 옮겨 담는다.
            const std::shared_ptr<finish_function> held { finish };
            if (moving)
            {
                if (attempts <= 0)
                {
                    answer_failed(held, identifier, u8"The document picker could not be presented.");
                    return;
                }
                dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
                  present_picker(root, picker, held, identifier, attempts - 1);
                });
                return;
            }
            [target presentViewController:picker animated:YES completion:nil];
            // 10초까지 기다린다.
            watch_picker(picker, held, identifier, 100);
        }

        class folder_access
        {
        public:
            explicit folder_access(NSURL* const folder)
                : folder_ { folder }
                , acquired_ { [folder startAccessingSecurityScopedResource] == YES }
            {
            }
            folder_access(const folder_access&) = delete;
            folder_access& operator=(const folder_access&) = delete;
            ~folder_access()
            {
                if (acquired_)
                    [folder_ stopAccessingSecurityScopedResource];
            }

        private:
            NSURL* __strong folder_;
            bool acquired_;
        };

        [[nodiscard]] NSArray<UTType*>* content_types(const std::vector<file_filter>& filters)
        {
            NSMutableArray<UTType*>* const types { [NSMutableArray array] };
            bool everything { filters.empty() };
            for (const file_filter& filter : filters)
                for (std::u8string extension : filter.extensions)
                {
                    while (extension.empty() == false && (extension.front() == u8'*' || extension.front() == u8'.'))
                        extension.erase(extension.begin());
                    if (extension.empty())
                    {
                        everything = true;
                        continue;
                    }
                    if (NSString* const text { macos::make_ns_string(extension) }; text != nil)
                        if (UTType* const type { [UTType typeWithFilenameExtension:text] }; type != nil)
                            [types addObject:type];
                }
            // 거르지 않으면 모든 파일이다 (`public.item`). 형식으로 옮기지 못한 확장자뿐이어도 그렇다.
            if (everything || types.count == 0)
                return @[ UTTypeItem ];
            return types;
        }

        [[nodiscard]] std::u8string path_of(NSURL* const url)
        {
            return url != nil && url.fileURL ? macos::from_ns_string(url.path) : std::u8string {};
        }
    }
}

@implementation LuilDocumentPickerDelegate {
    std::shared_ptr<std::function<void(luil::file_dialog_result)>> _finish;
    std::uint64_t _id;
    luil::file_dialog_kind _kind;
    std::u8string _name;
}

- (instancetype)initWithFinish:(std::shared_ptr<std::function<void(luil::file_dialog_result)>>)finish
                            id:(std::uint64_t)identifier
                          kind:(luil::file_dialog_kind)kind
                          name:(std::u8string)name
{
    self = [super init];
    if (self != nil)
    {
        _finish = std::move(finish);
        _id = identifier;
        _kind = kind;
        _name = std::move(name);
    }
    return self;
}

- (void)luilComplete:(luil::file_dialog_result)result
{
    // 선택기는 고름과 그만둠 가운데 하나만 부르지만, 두 번 불려도 답은 한 번이다.
    luil::ios::answer(_finish, std::move(result));
}

- (void)dealloc
{
    // 선택기가 고름도 그만둠도 알리지 않고 사라질 수 있다 (띄운 화면이 닫혀 함께 닫힘). 그때는 그만둠으로 답한다.
    // 해제하는 중이라 답은 run loop의 다음 차례에 낸다.
    if (_finish == nullptr || *_finish == nullptr)
        return;
    const std::shared_ptr<std::function<void(luil::file_dialog_result)>> finish { _finish };
    luil::file_dialog_result result {};
    result.id = _id;
    result.status = luil::file_dialog_status::cancelled;
    dispatch_async(dispatch_get_main_queue(), ^{
      luil::ios::answer(finish, result);
    });
}

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    static_cast<void>(controller);
    luil::file_dialog_result result {};
    result.id = _id;
    result.status = luil::file_dialog_status::chosen;
    const bool folder { _kind == luil::file_dialog_kind::folder || _kind == luil::file_dialog_kind::save };
    for (NSURL* const url in urls)
    {
        std::u8string path { luil::ios::path_of(url) };
        if (path.empty())
            continue;
        if (folder)
        {
            auto access { std::make_shared<luil::ios::folder_access>(url) };
            // 앱 컨테이너 안의 폴더는 별도 권한 없이도 접근할 수 있다.
            BOOL directory { NO };
            if ([NSFileManager.defaultManager fileExistsAtPath:url.path isDirectory:&directory] == NO || directory == NO)
            {
                result.status = luil::file_dialog_status::failed;
                result.error = u8"The selected folder is not accessible.";
                [self luilComplete:std::move(result)];
                return;
            }
            result.access = std::move(access);
        }
        if (_kind == luil::file_dialog_kind::save)
        {
            if (path.back() != u8'/')
                path.push_back(u8'/');
            path += _name;
        }
        result.paths.push_back(std::move(path));
        if (_kind != luil::file_dialog_kind::open_multiple)
            break;
    }
    if (result.paths.empty())
    {
        result.status = luil::file_dialog_status::failed;
        result.error = u8"The document picker returned no file path.";
    }
    else
    {
        // 열기는 `asCopy:YES`라 복사본이고, 저장은 폴더만 골라 이름을 붙였으므로 선택기가 교체를 묻지 않았다.
        result.copied = _kind == luil::file_dialog_kind::open || _kind == luil::file_dialog_kind::open_multiple;
        result.replace_unconfirmed = _kind == luil::file_dialog_kind::save;
    }
    [self luilComplete:std::move(result)];
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller
{
    static_cast<void>(controller);
    luil::file_dialog_result result {};
    result.id = _id;
    result.status = luil::file_dialog_status::cancelled;
    [self luilComplete:std::move(result)];
}

@end

namespace luil::ios {
    void run_file_dialog(UIViewController* const presenter, const file_dialog_request& request, std::function<void(file_dialog_result)> done)
    {
        const auto finish { std::make_shared<finish_function>(std::move(done)) };
        const auto fail = [&finish, &request](std::u8string error) {
            answer_failed(finish, request.id, std::move(error));
        };
        if (presenter == nil)
        {
            fail(u8"There is no view controller to present the document picker from.");
            return;
        }

        std::u8string name {};
        if (request.kind == file_dialog_kind::save)
        {
            auto selected { save_file_name(request) };
            if (selected.has_value() == false || macos::make_ns_string(*selected) == nil)
            {
                fail(u8"The save name must be a valid file name without a directory.");
                return;
            }
            name = std::move(*selected);
        }
        const bool folder { request.kind == file_dialog_kind::folder || request.kind == file_dialog_kind::save };
        // 열기는 복사본이다 (보안 범위 없이 읽힌다). 폴더는 복사할 수 없어 원본이다.
        UIDocumentPickerViewController* const picker { folder ? [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[ UTTypeFolder ]]
                                                              : [[UIDocumentPickerViewController alloc] initForOpeningContentTypes:content_types(request.filters) asCopy:YES] };
        if (picker == nil)
        {
            fail(u8"Failed to create the document picker.");
            return;
        }
        picker.allowsMultipleSelection = request.kind == file_dialog_kind::open_multiple;
        if (NSString* const initial { macos::make_ns_string(request.initial_folder) }; initial != nil && initial.length > 0)
            picker.directoryURL = [NSURL fileURLWithPath:initial isDirectory:YES];
        LuilDocumentPickerDelegate* const delegate { [[LuilDocumentPickerDelegate alloc] initWithFinish:finish id:request.id kind:request.kind name:std::move(name)] };
        picker.delegate = delegate;
        objc_setAssociatedObject(picker, &picker_delegate_key, delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        // 화면 전환은 1초 안에 끝난다. 넉넉히 5초까지 기다린다.
        present_picker(presenter, picker, finish, request.id, 50);
    }
}
