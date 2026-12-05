/* SPDX-License-Identifier: MIT */
typedef struct {
    char id[24],serial[24],name[192];
    int percent;
    bool muted,selected;
} ChromeAudioNode;

static struct {
    bool visible;
    ChromeAudioNode outputs[16],streams[24];
    int output_count,stream_count;
} chrome_audio;

static int chrome_audio_nodes(const Json *j,int array,ChromeAudioNode *nodes,int limit){
    int count=0;
    if(array<0||j->tokens[array].type!=J_ARRAY)return 0;
    for(int i=array+1;i<json_next(j,array)&&count<limit;i=json_next(j,i)){
        ChromeAudioNode node={0};
        jstring(j,i,"id",node.id,sizeof(node.id));
        jstring(j,i,"serial",node.serial,sizeof(node.serial));
        if(!node.id[0]||!node.serial[0])continue;
        jstring(j,i,"name",node.name,sizeof(node.name));
        node.percent=MIN(100u,json_uint(j,json_get(j,i,"percent"),0));
        node.selected=json_bool(j,json_get(j,i,"selected"),false);
        node.muted=json_bool(j,json_get(j,i,"muted"),false);
        nodes[count++]=node;
    }
    return count;
}

static void chrome_audio_accept(const Json *j){
    int page=json_get(j,0,"radio_page");
    char kind[24];jstring(j,page,"page",kind,sizeof(kind));
    if(strcmp(kind,"audio"))return;
    chrome_audio.output_count=chrome_audio_nodes(j,json_get(j,page,"outputs"),chrome_audio.outputs,G_N_ELEMENTS(chrome_audio.outputs));
    chrome_audio.stream_count=chrome_audio_nodes(j,json_get(j,page,"rows"),chrome_audio.streams,G_N_ELEMENTS(chrome_audio.streams));
}
