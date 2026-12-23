# Building the GizmoXR GX95 Quest Receiver

## Requirements
- Android SDK and NDK
- Java JDK and Gradle build environment
- Meta Quest with Developer Mode enabled
- ADB tools

## Build
From the repository root, configure the Android SDK location in src/tests/hello_xr/local.properties.

    .\src\tests\hello_xr\gradlew.bat -p src/tests/hello_xr assembleDebug

## Install
Connect the Quest using USB and authorize ADB debugging.

    adb install -r src/tests/hello_xr/build/outputs/apk/OpenGLES/debug/hello_xr-OpenGLES-debug.apk

## Launch

    adb shell monkey -p org.khronos.openxr.hello_xr.opengles 1

## Testing
The OpenGLES receiver was successfully gameplay tested on Quest 3 with Xbox GX95.

## Limitations
Experimental developer preview. Clean-machine build reproducibility has not been independently verified.
