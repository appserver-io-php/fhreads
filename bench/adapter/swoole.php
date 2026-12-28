<?php
/* Swoole shares containers instead of objects: Thread\Map, ArrayList, Queue, Lock and
 * Atomic\Long. Every thread is a script that gets them as arguments. */
use Swoole\Thread;

function sw_start(string $function, mixed ...$args): Thread {
	return new Thread(__DIR__ . '/swoole_thread.php', $function, ...$args);
}
function sw_result(Thread $t): mixed {
	$t->join();
	if ($t->getExitStatus() !== 0) throw new Exception('thread failed');
	return $t->getResult();
}
function spawn(array $tasks, mixed $shared, int $start, int $duration): array {
	return array_map('sw_result', array_map(fn($task) => sw_start('timed', $task, $shared, $start, $duration), $tasks));
}
