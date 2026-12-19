%macro SLB_LOG 1
    push si
    mov si, %1
    call slb_log
    pop si
%endmacro
