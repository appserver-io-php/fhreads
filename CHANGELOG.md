# Version 1.0.2

## Bugfixes

* Memory that finished threads have used goes back to the system on Linux. The C library kept it, so a process that starts many
  short threads grew over time although nothing used the memory any more

## Features

* None

# Version 1.0.1

## Bugfixes

* Can be built if `sockets` is installed as a shared extension, as with `docker-php-ext-install sockets`
* The child of a `pcntl_fork()` crashed on Linux when it started a thread, if threads had been running before the fork and PHP
  contains certain extensions, as the official Docker images do

## Features

* None

# Version 1.0.0

## Bugfixes

* None

## Features

* New implementation for PHP 8.6 (ZTS) with the API of pthreads v2 and parts of v3, replaces the functions `fhread_*`
* `Fhreads\Queue` and `Fhreads\Atomic` as faster alternatives to `synchronized()`, `wait()` and `notify()`
* No patch of the engine is necessary
* `README.md` is a program that paints a picture with threads, and `Dockerfile` runs it

# Version 0.1.0

## Bugfixes

* None

## Features

* Initial release
