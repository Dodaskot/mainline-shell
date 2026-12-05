/* SPDX-License-Identifier: MIT */
int mainline_shell_run(int argc,char **argv);
#ifdef MAINLINE_SHELL_KEYBOARD
int main(void){
    char name[]="mainline-shell-keyboard",role[]="--session-keyboard";
    char *args[]={name,role,0};
    return mainline_shell_run(2,args);
}
#else
int main(int argc,char **argv){return mainline_shell_run(argc,argv);}
#endif
