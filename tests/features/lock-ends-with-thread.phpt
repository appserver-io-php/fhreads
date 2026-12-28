--TEST--
What a thread locked with lock() is released when it ends
--FILE--
<?php
class L extends Thread {
    public $s;
    public $hold;
    public $owned;
    public function __construct($s, $hold) { $this->s = $s; $this->hold = $hold; }
    public function run() {
        if ($this->hold) {
            $this->s->lock();
            $this->s->lock();
            exit;
        }
        $this->owned = $this->s->unlock();
    }
}
$s = new Threaded;
$s->v = 1;
$l = new L($s, true);
$l->start();
$l->join();
var_dump($s->v);
/* runs on the same operating system thread */
$l = new L($s, false);
$l->start();
$l->join();
var_dump($l->owned, $s->lock(), $s->unlock(), $s->unlock());
?>
--EXPECT--
int(1)
bool(false)
bool(true)
bool(true)
bool(false)
