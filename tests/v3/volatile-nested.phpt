--TEST--
Nested Volatile objects replaced by two threads
--FILE--
<?php
require __DIR__ . '/../helpers.inc';

class Node extends Volatile {}

class TestNestedWrite extends Thread {
    private $shared;

    public function __construct(Volatile $shared) {
        $this->shared = $shared;
    }

    public function run() {
        var_dump(get_class($this->shared['queue'][0]));

        /* link to a new member, then replace the old one */
        $this->shared['queue'][1] = $this->shared['queue'][0];
        $this->shared['queue'][0] = new Volatile();

        sync_set($this->shared, 'written');
        sync_wait($this->shared, 'read');

        var_dump(get_class($this->shared['queue'][1]));
    }
}

class TestNestedRead extends Thread {
    private $shared;

    public function __construct(Volatile $shared) {
        $this->shared = $shared;
    }

    public function run() {
        sync_wait($this->shared, 'written');
        var_dump(get_class($this->shared['queue'][1]));
        $this->shared['queue'][1] = new Node();
        sync_set($this->shared, 'read');
    }
}

class Test extends Thread {
    public function run() {
        $queue = new Volatile();
        $queue[0] = new Volatile();

        $shared = new Volatile();
        $shared['queue'] = $queue;

        $thread = new TestNestedWrite($shared);
        $thread->start();

        $thread2 = new TestNestedRead($shared);
        $thread2->start();

        $thread2->join();
        $thread->join();
    }
}
$thread = new Test();
$thread->start();
$thread->join();
?>
--EXPECT--
string(8) "Volatile"
string(8) "Volatile"
string(4) "Node"
