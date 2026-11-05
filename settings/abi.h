#ifndef BS_SETTINGS_ABI_H
#define BS_SETTINGS_ABI_H
#include <stddef.h>
/* Itanium C++ ABI: nontrivial shared_ptr arguments are invisible references.
 * These declarations describe calls, not replacements for toolkit classes. */
struct native_string { const char *data; size_t size; char local[16]; };
struct native_shared { void *pointer; void *control; };
#define CTOR1 "_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE"
#define CTOR2 "_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE"
#define ADD_RAW "_ZN9Container9addPromptEP6Prompt"
#define ADD_SHARED "_ZN9Container9addPromptESt10shared_ptrI6PromptE"
#define ADD_INDEX "_ZN9Container9addPromptESt10shared_ptrI6PromptEi"
#define CLEAR "_ZN9Container5clearEv"
#define DTOR1 "_ZN9ContainerD1Ev"
#define DTOR2 "_ZN9ContainerD2Ev"
#define LABEL_CTOR "_ZN5LabelC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"
#define ACTION_CTOR "_ZN11BasicActionC1ESt10shared_ptrI5LabelEP9Container"
#define PROMPT_DTOR "_ZN6PromptD1Ev"
#define PROMPT_DELETE "_ZN6PromptD0Ev"
#define GET_APP "_ZNK9Container10getBaseAppEv"
#define GET_PROXY "_ZNK7BaseApp20getActivityMngrProxyEv"
#define LAUNCH "_ZN8hwcommon21DBusActivityMngrProxy18launchWithArgumentERKiRKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEbb"
int bs_settings_ready(int present);
#endif
