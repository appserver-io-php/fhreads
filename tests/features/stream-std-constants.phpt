--TEST--
STDIN, STDOUT and STDERR inside threads
--FILE--
<?php
class T extends Thread {
    public function run() {
        var_dump(is_resource(STDIN), is_resource(STDOUT), is_resource(STDERR));
        fwrite(STDOUT, "written to STDOUT\n");
        $this->out = STDOUT;
    }
}
for ($i = 0; $i < 2; $i++) {
    $t = new T;
    $t->start();
    $t->join();
}
fwrite($t->out, "through a member\n");
unset($t);
/* the end of the threads did not close them */
fwrite(STDOUT, "main\n");
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
written to STDOUT
bool(true)
bool(true)
bool(true)
written to STDOUT
through a member
main
