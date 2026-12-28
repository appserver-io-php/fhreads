--TEST--
Parameter type check with an object read from a member
--FILE--
<?php
class Test extends Thread {
    private $member;

    public function __construct(Custom $member) {
        $this->member = $member;
    }

    public function run() {
        $this->method((object) $this->member);
    }

    public function method(Custom $member) {
        var_dump(get_class($member));
    }
}

class Custom extends Threaded {}

$member = new Custom();
$test = new Test($member);
$test->start() && $test->join();

var_dump($test);
?>
--EXPECTF--
string(6) "Custom"
object(Test)#%d (1) {
  ["member"%S]=>
  object(Custom)#%d (0) {
  }
}
