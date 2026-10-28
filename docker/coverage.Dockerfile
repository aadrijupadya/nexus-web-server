### Coverage container ###
FROM git-good:base AS coverage

COPY . /usr/src/project
# Static assets, made explicit so the coverage build always has them.
COPY www /usr/src/project/www
COPY www2 /usr/src/project/www2
WORKDIR /usr/src/project/build_coverage
# ctest runs from this directory, so also provide ./www and ./www2 here.
COPY www ./www
COPY www2 ./www2

# Instrumented build; `make coverage` runs ctest, then gcovr (prints summary)
RUN cmake -DCMAKE_BUILD_TYPE=Coverage ..
RUN make coverage
