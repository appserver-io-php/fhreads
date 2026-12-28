--TEST--
wait() and notify()
--FILE--
<?php
class ThreadTest extends Thread {
    public $sent;

    public function __construct() {
        $this->sent = false;
    }

    public function run() {
        $this->synchronized(function ($self) {
            $self->sent = true;
            $self->notify();
        }, $this);
    }
}
$thread = new ThreadTest();
if ($thread->start()) {
    $thread->synchronized(function ($me) {
        if (!$me->sent) {
            var_dump($me->wait());
        } else {
            var_dump($me->sent);
        }
    }, $thread);
    $thread->join();
} else {
    printf("bool(false)\n");
}
?>
--EXPECT--
bool(true)
