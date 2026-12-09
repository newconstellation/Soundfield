#include "MicPermission.h"

#include <juce_events/juce_events.h>

#import <AVFoundation/AVFoundation.h>

namespace sf2app::mic
{

Access access()
{
    switch ([AVCaptureDevice authorizationStatusForMediaType: AVMediaTypeAudio])
    {
        case AVAuthorizationStatusAuthorized:    return Access::granted;
        case AVAuthorizationStatusNotDetermined: return Access::notAsked;
        case AVAuthorizationStatusDenied:
        case AVAuthorizationStatusRestricted:
        default:                                 return Access::denied;
    }
}

void request (std::function<void (bool)> done)
{
    if (access() != Access::notAsked)
    {
        const bool granted = access() == Access::granted;
        juce::MessageManager::callAsync ([done, granted] { if (done) done (granted); });
        return;
    }

    [AVCaptureDevice requestAccessForMediaType: AVMediaTypeAudio
                             completionHandler: ^(BOOL granted)
    {
        juce::MessageManager::callAsync ([done, granted] { if (done) done (granted == YES); });
    }];
}

void openPrivacySettings()
{
    juce::URL ("x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone").launchInDefaultBrowser();
}

} // namespace sf2app::mic
