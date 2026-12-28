--TEST--
A worker survives exceptions, fatal errors and exit() of its tasks
--FILE--
<?php
class Task extends Threaded {
    public $how;
    public function __construct($how) { $this->how = $how; }
    public function run() {
        match ($this->how) {
            'exception' => throw new Exception('failing task'),
            'fatal' => eval('interface I { function a(); } class C implements I {}'),
            'exit' => exit(),
            default => print("fine\n"),
        };
    }
}
$w = new Worker;
$w->start();
$tasks = [];
foreach (['exception', 'fine', 'fatal', 'fine', 'exit', 'fine'] as $how) {
    $w->stack($tasks[] = new Task($how));
}
var_dump($w->shutdown());
echo json_encode([$tasks[0]->isTerminated(), $tasks[1]->isTerminated(), $tasks[2]->isTerminated(), $tasks[5]->isTerminated()]), "\n";
var_dump(str_contains($tasks[0]->getTerminationInfo()['message'], 'failing task'));
?>
--EXPECTF--
Fatal error: Uncaught Exception: failing task in %s:%d
%A
fine

Fatal error: Class C contains 1 abstract method %A
fine
fine
bool(true)
[true,false,true,false]
bool(true)
