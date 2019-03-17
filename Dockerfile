FROM zachpodbielniak/podnet:latest

WORKDIR /podomation
COPY . .

RUN pacman -S --noconfirm python-requests
RUN make install_deps
RUN make debug -j
RUN make install_debug
RUN make install_headers
RUN make server_debug
RUN make modules -j

CMD ["./bin/podomation_d", "--config", "Config"]