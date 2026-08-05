///****includes****//////

#define _DEFAULT_SOURCE
#define _BSD_SOURCE
#define _GNU_SOURCE


#include <unistd.h>
#include <termios.h>  //contains termios structure and functions for terminal I/O control
#include <stdlib.h>
#include <sys/types.h>
#include <stdio.h>
#include <ctype.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <string.h>
#include <time.h>
#include <stdarg.h>
#include <fcntl.h>

//****defines****//////
#define CTRL_KEY(k) ((k) & 0x1f) // macro to convert
#define KIL0_VERSION "0.01" //macro to define version number of the editor
#define KILO_TAB_STOP 8 // constant for tab size
#define KILO_QUIT_TIMES 3

enum editorKey{
    BACKSPACE = 127,
    ARROW_LEFT = 1000,
    ARROW_RIGHT,
    ARROW_UP,
    ARROW_DOWN,
    DEL_KEY,
    HOME_KEY,
    END_KEY,
    PAGE_UP,
    PAGE_DOWN
};


///*data****//////
typedef struct erow{
    int size; // size of the row in characters
    char *chars; // pointer to the characters in the row
    int rsize;
    char *render;
} erow;




struct editorConfig{
    int cy; // cursor y position
    int cx; // cursor x position
    int rx;
    int screenrows; // number of rows in the terminal
    int screencols; // number of columns in the terminal
    int rowoff; //number of rows scrolled off the top of the screen
    int coloff; //number of columns scrolled off the left of the screen
    int numrows; // number of rows in the text buffer
    struct termios orig_termios; // store original terminal settings
    erow *row;
    int dirty; 
    char *filename; // file being edited
    char statusmsg[80]; // status message to display in the status bar
    time_t statusmsg_time; // time when the status message was set
};

struct editorConfig E; // global variable to store editor configuration

//***prototypes **/
void editorSetStatusMessage(const char *fmt, ...);
void editorRefreshScreen();
char *editorPrompt(char *prompt);

////*****terminal*****//////
void die(const char *s){

    write(STDOUT_FILENO,"\x1b[2J",4); // clear the screen using ANSI escape code
    write(STDOUT_FILENO,"\x1b[H",3); // move cursor to top-left corner using ANSI escape code

    perror(s); // print error message to standard error
    exit(1); // exit program with status code 1
}

void disableRawMode(){

    if (tcsetattr(STDIN_FILENO,TCSAFLUSH,&E.orig_termios) == -1) {
        die("tcsetattr");
    }
}

void enableRawMode(){

    if ( tcgetattr(STDIN_FILENO, &E.orig_termios) == -1) {
        die("tcgetattr");
    }
    atexit(disableRawMode); // register disableRawMode to be called at exit of prgram to restore original terminal settings


    struct termios raw = E.orig_termios; // copy original terminal settings to raw variable to modify it for raw mode

    

    raw.c_iflag &= ~(ICRNL|IXON); // disable ICRNL and IXON flags to disable carriage return to newline translation and software flow control in raw mode
    raw.c_iflag &= ~(BRKINT|INPCK|ISTRIP); // disable BRKINT, INPCK, and ISTRIP flags to disable break processing, parity checking, and stripping of the eighth bit in raw mode
    raw.c_cflag |= (CS8);  // disable OPOST flag to disable output processing in raw mode 
    raw.c_oflag &= ~(OPOST)  ; // disable OPOST flag to disable output processing in raw mode
    raw.c_lflag &= ~(ECHO| ICANON| ISIG | IEXTEN); // disable ECHO and ICANON flags to enable raw mode
    raw.c_cc[VMIN] = 0; // set minimum number of bytes of input before read() returns to 0 for non-blocking input in raw mode
    raw.c_cc[VTIME] = 1; // set timeout for read() to 1/10th of a second in raw mode

    if ((tcsetattr(STDIN_FILENO,TCSAFLUSH,&raw)) == -1) {
        die("tcsetattr");
    }



}


int editorReadkey(){
    int nread;
    char c;
    while ((nread = read(STDIN_FILENO,&c,1))!= 1){
        if (nread == -1 && errno != EAGAIN) die("read"); // read a single byte from standard input into variable c and check for errors, if read returns -1 and errno is not EAGAIN, call die function to handle error  
    }

    if (c == '\x1b'){
        char seq[3];

        if (read(STDIN_FILENO, &seq[0],1) != 1) return '\x1b'; // if read fails, return escape character
        if (read(STDIN_FILENO, &seq[1],1) != 1) return '\x1b'; // if read fails, return escape character    

        if (seq[0]=='['){ // if the first character of the escape sequence is '[', check the second character to determine which arrow key was pressed and return corresponding character for movement
            if (seq[1] >= '0' && seq[1] <= '9'){
                if (read(STDIN_FILENO, &seq[2],1)!=1) return '\x1b';    
                if (seq[2]== '~'){  // if the third character is '~', check the second character to determine if it is a page up or page down key and return corresponding character for movement
                    switch (seq[1]){
                        case '1': return HOME_KEY;
                        case '3': return DEL_KEY;
                        case '4': return END_KEY;
                        case '5': return PAGE_UP;
                        case '6': return PAGE_DOWN;
                        case '7': return HOME_KEY;
                        case '8': return END_KEY;
                    }
                }
            }else{
            switch (seq[1]){
                case 'A': return ARROW_UP; // up arrow key
                case 'B': return ARROW_DOWN; // down arrow key
                case 'C': return ARROW_RIGHT; // right arrow key
                case 'D': return ARROW_LEFT; // left arrow key
                case 'H': return HOME_KEY; // home key
                case 'F': return END_KEY; // end key
            }
        }
        }else if (seq[0] == 'O'){ // if the first character of the escape sequence is 'O', check the second character to determine if it is a home or end key and return corresponding character for movement
            switch (seq[1]){
                case 'H': return HOME_KEY; // home key
                case 'F': return END_KEY; // end key
            }
        }


    return '\x1b'; // if the escape sequence is not recognized, return escape character

    }else{
    return c;
    }
}




int getCursorPosition(int *rows, int *cols){

    char buf[32];
    unsigned int i = 0;

    if(write(STDOUT_FILENO,"\x1b[6n",4) != 4) return -1; // write ANSI escape code to request cursor position report from terminal

    
    while (i < sizeof(buf) - 1){
        if (read(STDIN_FILENO,&buf[i],1) != 1) break;
        if (buf[i] == 'R') break;
        i++;
    } // read response from terminal into buffer until 'R' character is encountered or buffer is full

    buf[i] = '\0';
    
    if (buf[0] != '\x1b' || buf[1] != '[') return -1;
    if (sscanf(&buf[2],"%d;%d",rows,cols) != 2) return -1;  // parse cursor position report from buffer using sscanf to extract row and column numbers and store them in provided pointers


    return 0;
}





int getWindowSize(int *rows, int *cols){

    struct winsize ws; // structure to hold window size information returned by ioctl system call

    if (ioctl(STDOUT_FILENO,TIOCGWINSZ, &ws)== -1 || ws.ws_col ==0){
        if(write(STDOUT_FILENO,"\x1b[999C\x1b[999B",12) != 12) return -1; // write ANSI escape code to move cursor to bottom-right corner of terminal to determine window size if ioctl fails or returns zero columns
        return getCursorPosition(rows,cols);
    }else{
        *cols = ws.ws_col;
        *rows = ws.ws_row;
        return 0;  // return 0 to indicate success in getting window size using ioctl
    }

}

///**row operations */

int editorRowCxToRx(erow *row, int cx){
    int rx = 0;
    int j;
    for (j= 0; j< cx ; j++){
        if (row->chars[j] == '\t'){
           rx += (KILO_TAB_STOP-1) - (rx % KILO_TAB_STOP); //setting rx using tab stops 
        }
        rx++;
    }
    return rx;
}

void editorUpdateRow(erow *row){
    int tabs = 0;
    int j = 0;
   

    for (j = 0; j<row->size; j++){
        if (row->chars[j] =='\t') tabs++;// tab counter 
    }
    free(row->render); //  free memory allocated for previous rendered row
    row->render = malloc(row->size + tabs*(KILO_TAB_STOP-1) + 1);// account for tabs in rendered row size, adding 1 for null terminator


    int idx = 0;
    for (j=0 ; j<row->size; j++){
        if (row->chars[j] == '\t'){ //if character is a tab, add spaces 
            row->render[idx++] = ' ';
            while(idx % KILO_TAB_STOP != 0) row->render[idx++] = ' '; //add spaces untill we reach the next tab stop
        }else{
            row->render[idx++] = row->chars[j]; //otherwise, copy character to rendered row
        }
    }
    row->render[idx] = '\0'; //add null terminator to the end of 
    row->rsize = idx ;
}

void editorInsertRow(int at ,char *s, size_t len){
    if (at<0 || at > E.numrows) return; 
    E.row = realloc(E.row, sizeof(erow) * (E.numrows + 1)); // reallocate memory for the row array to accommodate a new row
    memmove(&E.row[at+1], &E.row[at], sizeof(erow)*(E.numrows - at)); //shift rows after the insertion point by one position down 



    E.row[at].size = len;
    E.row[at].chars = malloc(len+1); // allocate memory for row characters, adding 1 for null terminator
    memcpy(E.row[at].chars,s,len); // copy line into row characters using memcpy
    E.row[at].chars[len] = '\0'; // add null terminator to end of row characters
    E.row[at].rsize = 0;
    E.row[at].render = NULL;
    editorUpdateRow(&E.row[at]);



    
    E.numrows++; // increment number of rows since we have added a new 
    E.dirty++; // increment dirty buffer whenever a 
}



void editorFreeRow(erow *row) {
  free(row->render);
  free(row->chars);
}//free memory allocated for the rendered row and the characters in the row

void editorDelRow(int at) {
  if (at < 0 || at >= E.numrows) return;
  editorFreeRow(&E.row[at]);
  memmove(&E.row[at], &E.row[at + 1], sizeof(erow) * (E.numrows - at - 1)); // shift rows after the deleted row up by one position using memmove
  E.numrows--; // decrement number of rows after deletion
  E.dirty++; // modify dirty buffer 
}

void editorRowInsertChar(erow *row, int at , int c){ 
      if (at < 0 || at > row->size) at = row->size; // set insertion point to end of row if it's out of bounds
      row->chars = realloc(row->chars, row->size + 2); // reallocate memory for new characters and a null terminator
      memmove(&row->chars[at +1], &row->chars[at],row->size - at +1); //shift characters to the right after insertion point 
      row->size++;
      row->chars[at] = c;
      editorUpdateRow(row);
      E.dirty++; //increased dirty buffer whenever a character is inserted
    }

void editorRowAppendString(erow *row, char *s, size_t len) {
  row->chars = realloc(row->chars, row->size + len + 1); //reallocate memory for new character accomodation
  memcpy(&row->chars[row->size], s, len); // copy new string to the end of the row's characters using memcpy
  row->size += len; // update row size to include new string
  row->chars[row->size] = '\0'; // add null terminator to the end of the row's charactes
  editorUpdateRow(row); // update the rendered row to reflect changes made  
  E.dirty++;
}

    
void editorRowDelChar(erow *row, int at) {
  if (at < 0 || at >= row->size) return; //check if the deletion point is valid

  memmove(&row->chars[at], &row->chars[at + 1], row->size - at); //using memcopy to override the character at deletion point with characters to the right
  row->size--;
  editorUpdateRow(row);
  E.dirty++;
}// delete character at specific postion in row


void editorDelChar() {
  if (E.cy == E.numrows) return;
  if (E.cx == 0 && E.cy  ==0) return;// check if the cursor is at the beginning of the row 
  erow *row = &E.row[E.cy];
  if (E.cx > 0) {
    editorRowDelChar(row, E.cx - 1);
    E.cx--; 
  } else {
    E.cx = E.row[E.cy-1].size; //  move cursor to the end of previos vow
    E.cx = E.row[E.cy - 1].size;
    editorRowAppendString(&E.row[E.cy - 1], row->chars, row->size);
    editorDelRow(E.cy);
    E.cy--;
  };

} // implement editorDelchar to delete character to the left of the cursor position in current row





////Editor Operations///
void editorInsertChar(int c){
    if (E.cy == E.numrows){
      editorInsertRow(E.numrows,"",0);//if cursor is at the end of file ,append a new row
    } 
    editorRowInsertChar(&E.row[E.cy], E.cx , c); //insert character at cursor position in current row
    E.cx++; // move cursor to right after isnertion  
}

void editorInsertNewline() {
  if (E.cx == 0) {
    editorInsertRow(E.cy, "", 0); // insert a new row at the current cursor position
  } else {
    erow *row = &E.row[E.cy]; // get current row at cursor position
    editorInsertRow(E.cy + 1, &row->chars[E.cx], row->size - E.cx); //insert a new row after the current row and copy the characters to the right of the cursor position
    row = &E.row[E.cy]; // update row pointer to current row   
    row->size = E.cx; //update size of current row to reflect the character to the left of cursor
    row->chars[row->size] = '\0';
    editorUpdateRow(row); 
  }
  E.cy++; // move cursor down
  E.cx = 0; // move cursor to beginning of new row 
}

///** IO handling**//// */
void editorOpen(char *filename){
    free(E.filename); // free memory allocated for previous file 
    E.filename = strdup(filename); // duplicate filename string and store it in editor config


    FILE *fp = fopen(filename,"r");
    if (!fp) die("fopen"); // if file cannot be opened, call die function to handle error

    char *line= NULL;
    size_t linecap = 0;
    ssize_t linelen;// look up when to use the different number data types
     
     // read a line from the file into line buffer and store its length in linelen    
    while ((linelen = getline(&line, &linecap, fp)) != -1){
        while (linelen >0 && (line[linelen -1] == '\n' || line[linelen -1] == '\r')) linelen--; // remove any trailing newline or carriage return characters from the end of the line
    
        editorInsertRow(E.numrows,line,linelen); // append the line to the editor's text buffer using editorInsertRow function
       
    }
    free(line); // free memory allocated for line buffer
    fclose(fp); // close the file pointer
    E.dirty = 0 ; // set dirty flag to zero whenever a file is open
}

char *editorRowsToString(int *buflen) {
  int totlen = 0;
  int j;
  for (j = 0; j < E.numrows; j++)
    totlen += E.row[j].size + 1; // add 1 for the newline character at the end

  *buflen = totlen; // buffer length set to total length of all rows
  char *buf = malloc(totlen); //allocate memory
  char *p = buf; // pointer to current position in buffer

  for (j = 0; j < E.numrows; j++) {
    memcpy(p, E.row[j].chars, E.row[j].size); // copy characters of current row to buffer
    p += E.row[j].size; //advance pointer to end of copied characters
    *p = '\n'; // add newline character to buffer
    p++; //advance pointer to immediate next position in buffer
  }
  return buf;
}



void editorSave(){
     //first check if file exist
     if (E.filename == NULL){
        E.filename = editorPrompt("Save as: %s Press ESC to cancel");
        if (E.filename == NULL){
            editorSetStatusMessage("Save aborted");
            return;
        }
    };
     /// convert editor contents to string
     int len ;
     char *buf = editorRowsToString(&len);
     //open and read file or create file
     int fd = open(E.filename, O_RDWR | O_CREAT,0644);
    if (fd != -1) {
    if( ftruncate(fd, len) != -1) {
      if (write(fd, buf, len) == len) {
        close(fd);
        free(buf);
        E.dirty = 0; //set dirty flag to zero whenever file is saved
        editorSetStatusMessage("%d bytes written to disk",len);
        return;
      }
    }
    close(fd);
  }
  free(buf);
  editorSetStatusMessage("Can't save! I/O error: %s", strerror(errno)); // convert error message to human readable code 
}


///***append buffer****/

struct abuf{
    char *b;
    int len;
};

#define ABUF_INIT {NULL,0} // macro to initialize an abuf struct with NULL buffer and length 0


void abAppend(struct abuf *ab, const char *s , int len){

    char *new = realloc(ab->b, ab->len + len); // reallocate buffer to size of current buffer plus length of new string to append

    if (new == NULL) return; // if reallocation fails, return without modifying buffer

    memcpy(&new[ab->len],s,len); // copy new string to end of current buffer
    ab->b = new; // update buffer pointer to new buffer 
    ab -> len += len ; // update length of buffer to include new string
}


void abfree(struct abuf *ab){
    free(ab->b); // free buffer memory
}

///*****output*****//////
void editorScroll(){
    E.rx = 0;
    if (E.cy < E.numrows){
        E.rx = editorRowCxToRx(&E.row[E.cy], E.cx); // counts from 0 ot E.cx and converts E.cx to E.cx 
    }
    if (E.cy < E.rowoff){
        E.rowoff = E.cy; // if cursor is above the visible window, scroll up to make it visible
    }
    if (E.cy >= E.rowoff + E.screenrows){
        E.rowoff = E.cy - E.screenrows + 1; // if cursor is below the visible window, scroll down to make it visible
    }
    if (E.rx < E.coloff){
        E.coloff = E.rx; // if cursor is to the left of the visible window, scroll left to make it visible
    }
    if (E.rx >= E.coloff + E.screencols){
        E.coloff = E.rx - E.screencols + 1; // if cursor is to the right of the visible window, scroll right to make it visible
    }
}

void editorDrawRows(struct abuf *ab){
    int y;
    for (y=0 ; y < E.screenrows ; y++){
      int filenow = y + E.rowoff;  
      if (filenow >= E.numrows){ // if the current row is within the number of rows in the text buffer, append the characters of that row to the buffer
        if (E.numrows==0 && y == E.screenrows/3){
            char welcome[80];
            int welcomelen = snprintf(welcome, sizeof(welcome), "Kilo editor -- version %s", KIL0_VERSION); // create welcome message with version number using snprintf to format string and store it in welcome buffer

            if (welcomelen > E.screencols) welcomelen = E.screencols;
            int padding = (E.screencols - welcomelen) / 2; // calculate padding to center welcome message based on screen width and message length
            if (padding){
                abAppend(ab,"~",1); // append tilde character to buffer to indicate empty line
                padding--;
            }
            while (padding--) abAppend(ab," ",1); // asppend spaces to buffer for padding until desired padding is reached
            abAppend(ab,welcome, welcomelen); // append welcome message to buffer
        }else{
            abAppend(ab, "~", 1);
        }
    }
     else{ 
        int len = E.row[filenow].rsize - E.coloff; // get length of characters in current row
        if (len <0) len = 0; // if length is negative, set it to 0
        if (len > E.screencols) len = E.screencols; // if length of characters exceeds screen width, truncate it to fit within screen width
        abAppend(ab, &E.row[filenow].render[E.coloff], len); // append characters of current row to buffer, truncating if it exceeds screen width
     }


        abAppend(ab, "\x1b[K",3); // clear line from cursor to end using ANSI escape code

        if (y < E.screenrows -1){
            abAppend(ab, "\r\n", 2); // append newline characters to buffer to move cursor to last but one line
        }
    }
}

void editorDrawStatusBar(struct abuf *ab){
    abAppend(ab, "\x1b[7m",4); // enable inverted colors using ANSI escape code
    char status[80], rstatus[80];
    int len = snprintf(status, sizeof(status), "%.20s - %d lines %s", E.filename ? E.filename : "[No Name]", E.numrows, E.dirty ? "(modified)": ""); // write message to status buffer, use No Name if no filename is provided
    // snprintf returns number of characters written to buffer
    int rlen = snprintf(rstatus, sizeof(rstatus),"%d/%d",E.cy +1  , E.numrows); // write number of lines and current line 
    if (len > E.screencols) len = E.screencols; // if message length exceeds screen width . truncate to fit screen width
    abAppend(ab, status, len); //append status message to buffer 
    while (len < E.screencols){
        if (E.screencols - len == rlen){ // if the remaining space on the screen is equal to the lenght of message, append message to buffer
            abAppend(ab,rstatus,rlen);
            break;
        }else{
        abAppend(ab, " ",1); // append space to fill remaining space on the screen  
        len++;
        }
    }
    abAppend(ab, "\x1b[m",3); //disable inverted colors using ANSI
    abAppend(ab,"\r\n",2); // append newline characters to buffer
    
}
//TWEAKS TO MAKE: make status bar operate as a separate window from the view window, so it is not affected by scrolling and always remain visible  


void editorDrawMessageBar(struct abuf *ab){
    abAppend(ab,"\x1b[K",3);
    int msglen = strlen(E.statusmsg);
    if (msglen> E.screencols) msglen = E.screencols;
    if (msglen && time(NULL)-E.statusmsg_time < 5) abAppend(ab, E.statusmsg, msglen); // if there is a status message and it's been less than 5 seconds, append 
}

void editorRefreshScreen(){
    editorScroll();
    struct abuf ab = ABUF_INIT;

    abAppend(&ab, "\x1b[?25l", 6); // hide cursor using ANSI escape code

    
    abAppend(&ab, "\x1b[H", 3); // move cursor to top-left corner using ANSI escape code

    
    editorDrawRows(&ab); // draw the rows of the text buffer to the screen using editorDrawRows function and append them to the buffer
    editorDrawStatusBar(&ab);
    editorDrawMessageBar(&ab);

    char buf[32];
    snprintf(buf, sizeof(buf), "\x1b[%d;%dH", (E.cy - E.rowoff)+ 1, (E.rx- E.coloff) + 1); // create ANSI escape code to move cursor to current
    abAppend(&ab, buf, strlen(buf)); // append cursor movement code to buffer



    abAppend(&ab, "\x1b[?25h", 6); // show cursor using ANSI escape cod , 


    write(STDOUT_FILENO,ab.b,ab.len); // write buffer contents to standard output
    abfree(&ab); // free buffer memory
}


void editorSetStatusMessage(const char *fmt, ...){
    va_list ap; //type for holding multiple parameters
    va_start(ap, fmt); // initializes ap
    vsnprintf(E.statusmsg, sizeof(E.statusmsg), fmt, ap); // format status message using variable argument list and store it in editor config
    va_end(ap);
    E.statusmsg_time = time(NULL); // set status message time to current time
}


///*****input*****//////

char *editorPrompt(char *prompt) {
  size_t bufsize = 128;
  char *buf = malloc(bufsize); //allocating memory for a buffer
  size_t buflen = 0;
  buf[0] = '\0'; // initialiizing buffer to an empty string
  while (1) {
    editorSetStatusMessage(prompt, buf); // set status message to prompt with current buffer contents
    editorRefreshScreen();
    int c = editorReadKey();
    if( c == DEL_KEY || c == BACKSPACE || c == CTRL_KEY('h')){
        if (buflen != 0) buf[--buflen] = '\0'; //if user presses backspace or delete and buffer is not empty, remove the last character
    }
    else if(c == '\x1b'){
        editorSetStatusMessage(""); //clear status message if escape character
        free(buf);
        return NULL;// cancel prompt and return NUL
    }
    else if (c == '\r') {
      if (buflen != 0) {
        editorSetStatusMessage(""); // clear status message if user presses enter and buffer is not empty
        return buf; // return buffer contents
      }
    } else if (!iscntrl(c) && c < 128) { // if character is printable , add it to the buffer
      if (buflen == bufsize - 1) {
        bufsize *= 2;
        buf = realloc(buf, bufsize); // reallocate buffer when it is full
      }
      buf[buflen++] = c; // add character to buffer and increment buffer lenfth 
      buf[buflen] = '\0';
    }
  }
}

void initEditor(){
    E.cx = 0; // initialize cursor x position to 0
    E.cy = 0; // initialize cursor y position to 0
    E.rx = 0; // position in render field
    E.numrows = 0; // initialize number of rows to 0
    E.row = NULL; // initialize row pointer to NULL
    E.rowoff = 0; // position of the row at the top of the screen
    E.coloff = 0; // position of the column at the left of the screen
    E.filename = NULL; // initialize filename pointer to NULL
    E.statusmsg[0] = '\0'; // initalize status message to an empty string
    E.statusmsg_time = 0 ; // initialize status message time to 0
    E.dirty = 0;

    if(getWindowSize(&E.screenrows, &E.screencols) == -1){
        die("getWindowSize");
    } //
   E.screenrows -= 2; // leave one row for status bar
}



void editorMoveCursor(int key){
    erow *row = (E.cy >= E.numrows) ? NULL : &E.row[E.cy]; //if cursor is on a row that exists in the text buffer, set row pointer to that row, otherwise set it to NULL

    switch(key){
        case ARROW_LEFT:
          if (E.cx != 0){
            E.cx--;}else if (E.cy >0){ //check if we're at the beginning of a line and not on the first line
                E.cy--;
                E.cx = E.row[E.cy].size; //assign to the end of the previous line
            }
            break;
        case ARROW_RIGHT:
            if (row && E.cx < row->size){
            E.cx++;}else if (row && E.cx == row->size){
                E.cy++;
                E.cx = 0; // move to the beginning of the next line
            } //
            break;
        case ARROW_UP:
            if (E.cy != 0){
            E.cy--;
        }
            break;
        case ARROW_DOWN:
           if (E.cy < E.numrows){
            E.cy++;
           }
            break;                    
        }

        row = (E.cy >= E.numrows) ? NULL : &E.row[E.cy]; // update row pointer after moving cursor to new position
        int rowlen = row ? row->size : 0; // get length of current row, or 0 if row pointer is NULL
        if (E.cx > rowlen){
            E.cx = rowlen; // if cursor x position is greater than length of current row, set it to the end of the row
        }
    }

void editorProcessKeypress(){
    int c = editorReadkey();

    static int quit_times = KILO_QUIT_TIMES;

    switch (c){
    
    case '\r':
    //handle enter key press
        editorInsertNewline();
        break;

    case CTRL_KEY('q'):
    if (E.dirty && quit_times > 0){
        editorSetStatusMessage("WARNING!!!! File has unsaved changes. Press Ctrl-Q %d more times to quit",quit_times);
        quit_times--;
        return;
    }
        
        write(STDOUT_FILENO,"\x1b[2J",4); // clear the screen using ANSI escape code
        write(STDOUT_FILENO,"\x1b[H",3); // move cursor to top-left corner using ANSI escape code
        exit(0);
        break;

    case CTRL_KEY('s'):
        editorSave();
        break;
    
    case HOME_KEY:
        E.cx = 0; // move cursor to beginning of line
        break;
    case END_KEY:
        if (E.cy < E.numrows)
            E.cx = E.row[E.cy].size; // move cursor to end of line
        break;      
            
    case PAGE_UP:
    case PAGE_DOWN:
        {
            if (c == PAGE_UP){
                E.cy = E.rowoff; // move cursor to the top of the visible window
            } else if (c == PAGE_DOWN){
                E.cy = E.rowoff + E.screenrows -1;
                if (E.cy > E.numrows) E.cy = E.numrows; // if the cursor is beyond the last row , set it to that
            }

            int times = E.screenrows;
            while (times--)
                editorMoveCursor(c == PAGE_UP ? ARROW_UP : ARROW_DOWN);// move cursor up or down by one page (number of rows in the terminal) based on whether PAGE_UP or PAGE_DOWN key was pressed
        }        
        break;
    case DEL_KEY:
    if (c == DEL_KEY) editorMoveCursor(ARROW_RIGHT);
        editorDelChar();
        break;  
    case BACKSPACE:
    case CTRL_KEY('h'):
        break;



    case ARROW_UP:
    case ARROW_LEFT:
    case ARROW_DOWN:
    case ARROW_RIGHT:
        editorMoveCursor(c);
        break;    
        
    case CTRL_KEY('l'):
    case '\x1b':
        break;

    default:
        editorInsertChar(c);// insert character    
        break;

        }
     quit_times = KILO_QUIT_TIMES;    
}

///*****main****////
int main(int argc, char *argv[]){
   
   enableRawMode();
   initEditor();
   if (argc >= 2){
   editorOpen(argv[1]);
}
   
editorSetStatusMessage("HELP: Ctrl-S = save |Ctrl-Q = quit");
   while (1){
     editorRefreshScreen();
     editorProcessKeypress();
   }; 

   return 0;
}