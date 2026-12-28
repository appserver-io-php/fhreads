--TEST--
Pool with a class that is not a Worker
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class NoWorker {}
class Task extends Threaded {
    public function run() {}
}
foreach (['NoWorker', 'Missing', 'Thread'] as $class) {
    $result = thrown(function () use ($class) {
        $pool = new Pool(1, $class);
        $pool->submit(new Task);
        $pool->shutdown();
    });
    echo $class, ': ', $result === 'nothing' ? 'accepted' : 'refused', "\n";
}
/* an unused pool */
$pool = new Pool(2);
$pool->collect(function () { echo "never called\n"; });
$pool->shutdown();
echo "done\n";
?>
--EXPECT--
NoWorker: refused
Missing: refused
Thread: refused
done
