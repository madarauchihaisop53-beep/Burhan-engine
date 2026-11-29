#!/usr/bin/env sh
# BURHAN Engine Gradle launcher.
#
# The official gradle-wrapper.jar is a binary that could not be generated in the environment
# this project was authored in, so this script has two paths:
#   1. if gradle/wrapper/gradle-wrapper.jar exists, run the official wrapper exactly as usual;
#   2. otherwise download the *pinned* Gradle distribution from gradle-wrapper.properties
#      (same URL the official wrapper would use) into a local cache and run it.
# Either way the Gradle version is fixed, so builds are reproducible.
set -eu

APP_HOME=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROPS="$APP_HOME/gradle/wrapper/gradle-wrapper.properties"
JAR="$APP_HOME/gradle/wrapper/gradle-wrapper.jar"

if [ -n "${JAVA_HOME:-}" ] && [ -x "$JAVA_HOME/bin/java" ]; then
  JAVA_BIN="$JAVA_HOME/bin/java"
else
  JAVA_BIN=java
fi

if [ -f "$JAR" ]; then
  exec "$JAVA_BIN" -classpath "$JAR" org.gradle.wrapper.GradleWrapperMain "$@"
fi

URL=$(sed -n 's/^distributionUrl=//p' "$PROPS" | tr -d '\\' | tr -d '\r')
if [ -z "$URL" ]; then
  echo "gradlew: no distributionUrl in $PROPS" >&2
  exit 1
fi
VERSION=$(basename "${URL%-bin.zip}" | sed 's/^gradle-//')
CACHE="${BURHAN_GRADLE_HOME:-$HOME/.burhan-gradle}"
DIST="$CACHE/gradle-$VERSION"
ARCHIVE="$CACHE/gradle-$VERSION-bin.zip"

if [ ! -x "$DIST/bin/gradle" ]; then
  mkdir -p "$CACHE"
  echo "gradlew: Gradle $VERSION not cached, downloading" >&2
  echo "         $URL" >&2
  if command -v curl >/dev/null 2>&1; then
    curl -fsSL "$URL" -o "$ARCHIVE"
  elif command -v wget >/dev/null 2>&1; then
    wget -q "$URL" -O "$ARCHIVE"
  else
    echo "gradlew: need curl or wget to download Gradle" >&2
    exit 1
  fi
  if command -v unzip >/dev/null 2>&1; then
    unzip -q -o "$ARCHIVE" -d "$CACHE"
  else
    "$JAVA_BIN" -version >/dev/null 2>&1
    (cd "$CACHE" && jar xf "$ARCHIVE")
  fi
  rm -f "$ARCHIVE"
fi

exec "$DIST/bin/gradle" "$@"
