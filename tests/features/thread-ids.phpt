--TEST--
getThreadId(), getCreatorId() and getCurrentThreadId()
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class T extends Thread {
    public $control;
    public $seen;

    public function __construct($control) {
        $this->control = $control;
    }
    public function run() {
        $this->seen = [
            'self' => Thread::getCurrentThreadId() === $this->getThreadId(),
            'thread' => Thread::getCurrentThread() === $this,
            'creator' => $this->getCreatorId(),
        ];
        sync_inc($this->control, 'running');
        sync_wait($this->control, 'stop');
    }
}
$control = new Threaded;
$threads = $ids = [];
for ($i = 0; $i < 5; $i++) {
    $threads[$i] = new T($control);
    $threads[$i]->start();
}
sync_until($control, 'running', 5);
$main = Thread::getCurrentThreadId();
var_dump(is_int($main));
$ids[$main] = true;
foreach ($threads as $thread) {
    $ids[$thread->getThreadId()] = true;
    if ($thread->getCreatorId() !== $main || $thread->seen !== ['self' => true, 'thread' => true, 'creator' => $main]) {
        echo "wrong ids\n";
    }
}
/* unique among running threads */
var_dump(count($ids));
sync_set($control, 'stop');
foreach ($threads as $thread) $thread->join();
?>
--EXPECT--
bool(true)
int(6)
