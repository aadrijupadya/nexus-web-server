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
COPY --from=builder /usr/src/project/build/bin/web_server .

# Expose the port the server listens on
EXPOSE 80

# Use ENTRYPOINT to specify the binary name
ENTRYPOINT ["./web_server"]

# Use CMD to specify arguments to ENTRYPOINT (the port)
CMD ["80"]