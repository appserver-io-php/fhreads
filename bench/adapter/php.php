<?php
/* Ordinary objects: the lower limit, what the same code costs without sharing. */
class BShared { public $int = 1; public $other = 0; public $str32; public $str4k; public $arr; public $child; }
function b_array(array $a): mixed { return $a; }
