#!/bin/sh
# Compiles the Java side into classes.dex, which cmd/gui packages with every app.
# Needs a JDK in JAVA_HOME and an Android SDK in ANDROID_HOME, with a platform and build-tools.
set -e
cd "$(dirname "$0")"
platform=$(ls -d "$ANDROID_HOME"/platforms/android-* | sort -V | tail -1)
tools=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
"$JAVA_HOME/bin/javac" -nowarn -Xlint:-options -source 8 -target 8 -bootclasspath "$platform/android.jar" \
    -d "$out" com/absinthelab/gui/*.java
"$JAVA_HOME/bin/java" -cp "$tools/lib/d8.jar" com.android.tools.r8.D8 --release --min-api 24 \
    --lib "$platform/android.jar" --output "$out" $(find "$out" -name '*.class')
cp "$out/classes.dex" classes.dex
ls -l classes.dex
