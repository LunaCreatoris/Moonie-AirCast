# Recipes for the build image (docker/build.Dockerfile): image, shell.
# Imported by the root justfile, which defines in_build and in_tools. Owned by this area.

build_image_name := "moonie-aircast-build"

# Build the build image (linux/amd64; it only downloads and unpacks), tagged by the hash of its inputs and as the local alias
image:
    tag="$({{in_tools}} "bash docker/image-tag.sh")"; \
    if docker image inspect "{{build_image_name}}:$tag" >/dev/null 2>&1; then \
        echo "{{build_image_name}}:$tag is up to date"; \
    else \
        docker build --platform linux/amd64 -f docker/build.Dockerfile -t "{{build_image_name}}:$tag" {{quote(repo)}}; \
    fi; \
    docker tag "{{build_image_name}}:$tag" {{build_image}}; \
    echo "{{build_image_name}}:$tag"

# Open an interactive shell in the build image, with the repository and the Gradle volumes mounted
shell:
    {{docker_run}} -it --platform linux/amd64 {{gradle_volumes}} {{build_image}} bash
