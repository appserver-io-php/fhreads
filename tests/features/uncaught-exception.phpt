--TEST--
Uncaught exception: output, state and termination info
--FILE--
<?php
class T extends Thread {
    public function run() {
        throw new DomainException("boom");
    }
}
$t = new T;
$t->start();
var_dump($t->join());
var_dump($t->isTerminated());
$info = $t->getTerminationInfo();
var_dump($info['scope'], $info['function'], basename($info['file']), is_int($info['line']));
var_dump(str_contains($info['message'], 'boom'));
echo "main continues\n";
?>
--EXPECTF--
Fatal error: Uncaught DomainException: boom in %suncaught-exception.php:%d
Stack trace:
%A
  thrown in %suncaught-exception.php on line %d
bool(true)
bool(true)
string(1) "T"
string(3) "run"
string(22) "uncaught-exception.php"
bool(true)
bool(true)
main continues
