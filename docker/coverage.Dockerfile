### Coverage container ###
FROM git-good:base AS coverage

COPY . /usr/src/project
WORKDIR /usr/src/project/build_coverage

# Instrumented build; `make coverage` runs ctest, then gcovr (prints summary)
RUN cmake -DCMAKE_BUILD_TYPE=Coverage ..
RUN make coverage
