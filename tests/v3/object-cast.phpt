--TEST--
(object) cast of a Threaded member
--FILE--
<?php
class Test extends Thread {
    private $thing;
    private $member;

    public function __construct(Threaded $thing, Threaded $member) {
        $this->thing = $thing;
        $this->member = $member;
    }

    public function run() {
        $this->thing->member = (object) $this->member;
    }
}

$thing = new Threaded();
$member = new Threaded();

$test = new Test($thing, $member);

$test->start() && $test->join();

var_dump($thing);
var_dump($thing->member === $member);
?>
--EXPECTF--
object(Threaded)#%d (1) {
  ["member"]=>
  object(Threaded)#%d (0) {
  }
}
bool(true)
