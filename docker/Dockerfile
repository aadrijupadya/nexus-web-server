### Build/test container ###
# Define builder stage
FROM git-good:base AS builder

# Share work directory
COPY . /usr/src/project
WORKDIR /usr/src/project/build

# Build and test
RUN cmake ..
RUN make
RUN ctest --output-on-failure


### Deploy container ###
# Define deploy stage
FROM ubuntu:noble AS deploy

WORKDIR /usr/src/project

# Copy server output binary to "."
COPY --from=builder /usr/src/project/build/bin/webserver .
COPY --from=builder /usr/src/project/docker_config .

# Copy the static file content served by the StaticFileHandler locations
# in docker_config (roots /usr/src/project/www and /usr/src/project/www2)
COPY --from=builder /usr/src/project/www ./www
COPY --from=builder /usr/src/project/www2 ./www2

# Expose the port the server listens on
EXPOSE 80

# Use ENTRYPOINT to specify the binary name
ENTRYPOINT ["./webserver"]

# Use CMD to specify arguments to ENTRYPOINT (the config file)
CMD ["docker_config"]
