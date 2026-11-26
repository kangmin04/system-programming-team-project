/*
    main.c가 parse_line에서 채운 Pipeline 하나를 받음. (한번 엔터칠 때 한번 불림)
*/

#include <stdio.h>
#include <sys/stat.h>
#include <shell.h>

/*
    undo_plan은 파서가 만든 Pipeline을 읽고, "이 명령이 실행되면 어떤 파일이 바뀌는지"를 UndoPlan에 적어서 반환하는 함수
    입력된 명령어(argv[0])으로 규칙을 추측할뿐이다. - rm가 오면 뒤에 오는건 지우는거니까.. / mv가 오면 앞이 원래거고 뒤에가 새로운거.. 이런것들을 파악하는게 다임 
*/

enum change_kind {CH_DEL, CH_MOVE, CH_NEW, CH_MOD}; // delete, move, create, modify

// 메모 한줄 (rm a b 의 경우 => a 지움 한줄, )
typedef struct {
    int kind; //CH_DEL, CH_MOVE, CH_NEW, CH_MOD
    char path[512]; // filename
    char dest[512]; // mv, cp의 경우 destination
} Change; 

// rm a b의 경우 => a 지움 한줄, b 지움 한줄 총 두 줄 저장 
typedef struct {
    Change items[64]; 
    int count ; // Change 몇개인지(몇줄)
    int unsupported; // sudo같은 되돌릴수없는 명령있는지  ( 1이면 못되돌리는 명령어 포함 )
} UndoPlan; 

int undo_last(void); 

/* 
    undo_plan: "이 명령을 실행하면 어떤 파일이 바뀌는지 알아내는 것"
    undo_plan   → "rm a b c" 를 보고 → 메모: [지움 a, 지움 b, 지움 c]
*/
int undo_plan(const Pipeline* pl, UndoPlan* plan);

int undo_plan(const Pipeline* pl, UndoPlan* plan){
    plan->count = 0; 

    for(int arg_index = 0 ; arg_index < pl->n ; arg_index++){
        const Cmd* c = pl->cmds; 
        
        if(c->argv[0] == NULL) continue; 

        /* out이 존재하면 명령 자체가 > file로 출력하라는 리다이렉션임*/
        if(c->out != NULL){
            if(add(plan, exists(c->out) ? CH_MOD : CH_NEW , c->out, NULL) < 0){
                return -1; 
            }
        }
    }
}

static int add(UndoPlan* plan, int kind, const char* path, const char* dest){
    if(plan->count > 64) return -1; 
    Change* c; 

    c = &plan->items[plan->count]; 
    

}

static int exists(const char* path){
    struct stat st; 
    return stat(path, &st) == 0 ; 
}