# Builds fhreads and runs README.md:
#   docker build -t fhreads . && docker run --rm -t fhreads
FROM php:8.6-zts
COPY . /fhreads
WORKDIR /fhreads
RUN phpize && ./configure --enable-fhreads && make -j4 && make install && docker-php-ext-enable fhreads
CMD ["php", "README.md"]
