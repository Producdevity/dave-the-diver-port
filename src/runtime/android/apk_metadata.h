static constexpr jint unity_activity_orientation = 11;
static constexpr const char* requested_permissions[] = {
    "android.permission.INTERNET",
    "android.permission.ACCESS_NETWORK_STATE",
    "com.android.vending.BILLING",
    "android.permission.FOREGROUND_SERVICE",
    "android.permission.FOREGROUND_SERVICE_DATA_SYNC",
    "android.permission.WAKE_LOCK",
    "android.permission.RECEIVE_BOOT_COMPLETED",
    "com.mintrocket.drmobile.DYNAMIC_RECEIVER_NOT_EXPORTED_PERMISSION",
    "android.permission.VIBRATE",
    "com.android.vending.CHECK_LICENSE",
};
static void populateMetadata(Bundle& bundle) {
    bundle.integers["unity.splash-mode"] = 0;
    bundle.booleans["unity.splash-enable"] = true;
    bundle.booleans["unity.launch-fullscreen"] = true;
    bundle.booleans["unity.render-outside-safearea"] = true;
    bundle.strings["notch.config"] = "portrait|landscape";
    bundle.booleans["unity.auto-report-fully-drawn"] = true;
    bundle.booleans["unity.strip-engine-code"] = true;
    bundle.booleans["unity.run-without-focus"] = true;
    bundle.booleans["unity.auto-set-game-state"] = true;
    bundle.strings["com.google.android.play.billingclient.version"] = "9.0.0";
    bundle.strings["com.google.android.gms.games.version"] = "21.0.0";
    bundle.integers["com.google.android.gms.version"] = 12451000;
    bundle.strings["com.google.android.gms.games.APP_ID"] = "853213591028";
    bundle.booleans["com.android.vending.splits.required"] = true;
    bundle.strings["com.android.stamp.source"] = "https://play.google.com/store";
    bundle.strings["com.android.stamp.type"] = "STAMP_TYPE_DISTRIBUTION_APK";
    bundle.integers["com.android.vending.splits"] = 2131820546;
    bundle.integers["com.android.vending.derived.apk.id"] = 3;
}
