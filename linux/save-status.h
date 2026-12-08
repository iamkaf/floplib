/* wait4 encodes a normal exit in the high byte. Only these two
   normal exits confirm that the child wrote the checkpoint. */
static int save_result(int status)
{
    return status == 0 ? 0 : status == (1 << 8) ? 1 : -1;
}
