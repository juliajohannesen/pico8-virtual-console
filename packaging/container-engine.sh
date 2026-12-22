# Sourced by packaging/*/build.sh: pick Podman, falling back to Docker.
if [ -n "${CONTAINER_ENGINE:-}" ]; then
    engine=$CONTAINER_ENGINE
elif command -v podman >/dev/null 2>&1; then
    engine=podman
elif command -v docker >/dev/null 2>&1; then
    engine=docker
else
    echo "packaging: Podman or Docker is required" >&2
    exit 1
fi
