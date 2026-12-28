--TEST--
Values that were read more than once do not stay in memory when their object is gone
--DESCRIPTION--
What was kept depended on the addresses malloc() returns: with macOS most large blocks share one twin.
--INI--
memory_limit=128M
--FILE--
<?php
/* A thread that gets one large value after the other. */
$thread = new class extends Thread {
	public function run() {
		foreach ([
			'strings' => fn($i) => str_repeat(chr(65 + $i % 26), 30000 * 1024),
			'arrays' => fn($i) => range($i, $i + 1000000),
		] as $kind => $make) {
			$most = 0;
			for ($i = 0; $i < 40; $i++) {
				$job = new Threaded;
				$job->payload = $make($i);
				for ($n = 0; $n < 3; $n++) {
					$payload = $job->payload;
					$job->step = $n;
				}
				unset($payload, $job);
				$most = max($most, memory_get_usage());
			}
			echo $kind, ': ', $most < 40 << 20 ? 'fine' : "$most bytes in use between the jobs", "\n";
		}
	}
};
$thread->start();
$thread->join();
?>
--EXPECT--
strings: fine
arrays: fine
