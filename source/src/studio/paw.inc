/* Called on the same queue as the sensor's motion work. Preserve both
 * pre-edit registers, including boards with different X/Y defaults. */
int lism_paw_cpi(const struct device *dev,uint16_t desired,uint16_t *actual){
    static uint8_t original[2];
    static bool known;
    uint8_t before[2],after[2];
    if(!device_is_ready(dev))return -ENODEV;
    if(desired && (desired<RES_MIN || desired>RES_MAX || desired%RES_STEP))return -EINVAL;
    int rc=paw32xx_read_reg(dev,PAW32XX_CPI_X,&before[0]);
    if(!rc)rc=paw32xx_read_reg(dev,PAW32XX_CPI_Y,&before[1]);
    if(rc)return rc;
    if(!known){original[0]=before[0];original[1]=before[1];known=true;}
    uint8_t x=desired?desired/RES_STEP:original[0],y=desired?desired/RES_STEP:original[1];
    if(before[0]!=x || before[1]!=y){
        rc=paw32xx_write_reg(dev,PAW32XX_WRITE_PROTECT,WRITE_PROTECT_DISABLE);
        if(!rc)rc=paw32xx_write_reg(dev,PAW32XX_CPI_X,x);
        if(!rc)rc=paw32xx_write_reg(dev,PAW32XX_CPI_Y,y);
        if(!rc)rc=paw32xx_read_reg(dev,PAW32XX_CPI_X,&after[0]);
        if(!rc)rc=paw32xx_read_reg(dev,PAW32XX_CPI_Y,&after[1]);
        if(!rc && (after[0]!=x || after[1]!=y))rc=-EIO;
        if(rc){
            (void)paw32xx_write_reg(dev,PAW32XX_CPI_X,before[0]);
            (void)paw32xx_write_reg(dev,PAW32XX_CPI_Y,before[1]);
        }
        int protect=paw32xx_write_reg(dev,PAW32XX_WRITE_PROTECT,WRITE_PROTECT_ENABLE);
        if(rc || protect)return rc?rc:protect;
    }
    *actual=(x==y && x>=16 && x<=127)?x*RES_STEP:0;
    return 0;
}
