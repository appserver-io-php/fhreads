<?php
/* Entry script of the Swoole threads: calls a function of tasks.php. */
require_once __DIR__ . '/../tasks.php';
$args = Swoole\Thread::getArguments();
return array_shift($args)(...$args);
