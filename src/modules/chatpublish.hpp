/**
 * Game chat publish hooks.
 *
 * Two sites in FFXiMain. The outer one is the client's chat publish (thiscall, five stack
 * arguments, callee cleans 0x14). The inner one reports whether that publish wrote a log.
 * Both patterns have to be unique or neither is patched. A miss leaves Ashita's IncomingText
 * path in place and the native log up.
 */
#ifndef FARPLANEUI_CHATPUBLISH_HPP_INCLUDED
#define FARPLANEUI_CHATPUBLISH_HPP_INCLUDED

#if defined(_MSC_VER) && (_MSC_VER >= 1020)
#pragma once
#endif

#include <string>

namespace farplaneui
{
    auto InstallChatPublish(const char* logPath, std::string& note) -> bool;
    void RemoveChatPublish(void);
    auto ChatPublishReady(void) -> bool;
    void ChatAcceptPublished(int mode, const char* text);
} // namespace farplaneui

#endif
