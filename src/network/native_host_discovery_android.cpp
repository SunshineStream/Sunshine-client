/**
 * @file src/network/native_host_discovery_android.cpp
 * @brief Receives discovered endpoints from Android Network Service Discovery.
 */
// class header include
#include "src/network/native_host_discovery.h"

#if defined(SUNSHINE_NATIVE_CLIENT) && defined(__ANDROID__)
// standard includes
  #include <algorithm>
  #include <charconv>

// lib includes
  #include <jni.h>
  #include <SDL3/SDL.h>

namespace {

  /**
   * @brief Copy one scan field from Java and release its local reference.
   * @param env JNI environment for the discovery worker.
   * @param fields Result array from the activity.
   * @param index Field index.
   * @return Field contents, or an empty string when unavailable.
   */
  std::string copy_scan_field(JNIEnv *env, jobjectArray fields, jsize index) {
    const auto field = static_cast<jstring>(env->GetObjectArrayElement(fields, index));
    if (field == nullptr) {
      return {};
    }
    std::string text;
    if (const char *chars = env->GetStringUTFChars(field, nullptr); chars != nullptr) {
      text = chars;
      env->ReleaseStringUTFChars(field, chars);
    }
    env->DeleteLocalRef(field);
    return text;
  }

}  // namespace

namespace network {

  DiscoverHostsResult discover_native_hosts(uint32_t timeoutMilliseconds) {
    auto *env = static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv());
    if (env == nullptr) {
      return {{}, "Android host discovery could not attach to Java"};
    }
    if (env->PushLocalFrame(8) < 0) {
      env->ExceptionClear();
      return {{}, "Android host discovery could not allocate a JNI frame"};
    }

    DiscoverHostsResult result {};
    const auto activity = static_cast<jobject>(SDL_GetAndroidActivity());
    jobjectArray fields = nullptr;
    if (activity != nullptr) {
      const auto type = env->GetObjectClass(activity);
      const auto method = type != nullptr ? env->GetMethodID(type, "discoverSunshineHosts", "(I)[Ljava/lang/String;") : nullptr;
      if (method != nullptr) {
        const auto timeout = static_cast<jint>(std::min(timeoutMilliseconds, static_cast<uint32_t>(INT32_MAX)));
        fields = static_cast<jobjectArray>(env->CallObjectMethod(activity, method, timeout));
      }
    }
    if (!env->ExceptionCheck() && fields != nullptr && env->GetArrayLength(fields) > 0) {
      result.errorMessage = copy_scan_field(env, fields, 0);
      const jsize size = env->GetArrayLength(fields);
      for (jsize index = 1; index + 2 < size && !env->ExceptionCheck(); index += 3) {
        const std::string name = copy_scan_field(env, fields, index);
        const std::string address = copy_scan_field(env, fields, index + 1);
        const std::string portText = copy_scan_field(env, fields, index + 2);
        uint16_t port = 0;
        const auto parsed = std::from_chars(portText.data(), portText.data() + portText.size(), port);
        if (parsed.ec == std::errc {} && parsed.ptr == portText.data() + portText.size() && port != 0) {
          result.hosts.push_back({name, address, port});
        }
      }
    } else {
      result.errorMessage = "Android host discovery did not return a result";
    }
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
      result = {{}, "Android host discovery could not read the Java results"};
    }
    env->PopLocalFrame(nullptr);
    return result;
  }

}  // namespace network
#endif
